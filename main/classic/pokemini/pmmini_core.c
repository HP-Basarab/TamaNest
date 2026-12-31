/* Frontend integration for PokeMini (JustBurn, GPL-3.0-or-later).
 * Keep guest core separate from TamaNest / Epson / SPG / 6502 cores. */
#include "pmmini_core.h"
#include "PokeMini.h"
#include "Hardware.h"
#include "pmmini_resample.h"
#include "../classic_audio.h"   /* (TamaNest: our copy, main/classic) */
#include "esp_heap_caps.h"
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include <string.h>
#include <stdlib.h>
#include <limits.h>
#if MINX_AUDIOFREQ != 44100
#error "PokeMini must use its native 44100 Hz sample clock"
#endif
retro_log_printf_t log_cb = NULL;
static bool core_live;
static unsigned pmm_mode=CL_AUDIO_ENHANCED;
static cl_audio pmm_synth;
static int pmm_last_amp;
void pmm_audio_set_mode(unsigned mode){
    if(mode>=CL_AUDIO_COUNT)mode=CL_AUDIO_ENHANCED;
    __atomic_store_n(&pmm_mode,mode,__ATOMIC_RELAXED);
}
unsigned pmm_audio_mode(void){return __atomic_load_n(&pmm_mode,__ATOMIC_RELAXED);}
/* Called exclusively on the MINX worker, once per produced sample. */
unsigned pmm_audio_tone_mode(void){
    unsigned mode=pmm_audio_mode();
    if(mode==CL_AUDIO_ORIGINAL&&pmm_synth.profile!=mode){cl_audio_select_profile(&pmm_synth,mode);pmm_last_amp=0;}
    return mode;
}
int16_t pmm_audio_tone_sample(unsigned mode,int hz,int volume){
    /* Timer3 source follows the native PokeMini frequency calculation.
     * Use the exact Classic synth/ramps at the native 44100 Hz clock;
     * the existing FIR converts to 32000 Hz. Original PCM is untouched. */
    if(volume<0)volume=0;
    if(volume>16384)volume=16384;
    int amp=volume*15000/16384;
    uint32_t tone=(hz>0&&volume>0)?(uint32_t)hz:0u;
    /* The release ramp retains the current hardware volume; mute uses a
     * zero frequency (not zero amplitude), as in other Classics. */
    if(amp)pmm_last_amp=amp;else amp=pmm_last_amp;
    return mode==CL_AUDIO_ENHANCED?dt_audio_sample(&pmm_synth,tone,PMM_NATIVE_HZ,amp):cl_audio_sample(&pmm_synth,tone,PMM_NATIVE_HZ,amp);
}
static pmm_resampler resampler;
static uint32_t native_samples, output_samples;
extern volatile int MinxAudio_ReadPtr, MinxAudio_WritePtr;
extern int MinxAudio_FIFOMask;
static uint32_t underruns,dropped;
#define PMM_RING 8192u
static int16_t *audio_ring;
static unsigned wr,rd,tail_left;
static bool primed;
#define PMM_PREFILL 1024u
#define PMM_TAIL 4096u
static bool audio_active;
static portMUX_TYPE audio_mux=portMUX_INITIALIZER_UNLOCKED;
#define PMM_CAPTURE_SECONDS 10u
static int16_t *cap_native,*cap_output;
static unsigned cap_n,cap_o;
static bool cap_armed;
bool pmm_capture_arm(void){
    if(cap_native||cap_output)return false; /* one recording per session */
    int16_t *a=heap_caps_malloc(PMM_NATIVE_HZ*PMM_CAPTURE_SECONDS*2u,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    int16_t *b=heap_caps_malloc(PMM_OUTPUT_HZ*PMM_CAPTURE_SECONDS*2u,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!a||!b){free(a);free(b);return false;}
    portENTER_CRITICAL(&audio_mux);cap_native=a;cap_output=b;cap_n=cap_o=0;cap_armed=true;portEXIT_CRITICAL(&audio_mux);
    return true;
}
static void capture_native(const int16_t *in,unsigned n){
    portENTER_CRITICAL(&audio_mux);
    if(cap_armed&&audio_active){
        unsigned a=PMM_NATIVE_HZ*PMM_CAPTURE_SECONDS-cap_n;
        if(n>a)n=a;
        memcpy(cap_native+cap_n,in,n*2u);cap_n+=n;
        if(cap_n==PMM_NATIVE_HZ*PMM_CAPTURE_SECONDS&&cap_o==PMM_OUTPUT_HZ*PMM_CAPTURE_SECONDS)cap_armed=false;
    }
    portEXIT_CRITICAL(&audio_mux);
}
/* Called with audio_mux held. Capture the exact PCM handed to the codec path,
 * including any zero-padding at underflow, before user volume scaling. */
static void capture_output(const int16_t *out,size_t n){
    if(cap_armed&&audio_active){
        unsigned b=PMM_OUTPUT_HZ*PMM_CAPTURE_SECONDS-cap_o;
        if(n>b)n=b;
        memcpy(cap_output+cap_o,out,n*2u);cap_o+=(unsigned)n;
        if(cap_n==PMM_NATIVE_HZ*PMM_CAPTURE_SECONDS&&cap_o==PMM_OUTPUT_HZ*PMM_CAPTURE_SECONDS)cap_armed=false;
    }
}
static void wav32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static bool write_wav(const char *path,const int16_t *samples,unsigned n,unsigned hz){
    if(!n)return false;
    FILE *f=fopen(path,"wb");if(!f)return false;
    uint8_t h[44]={0};memcpy(h,"RIFF",4);wav32(h+4,36u+n*2u);memcpy(h+8,"WAVEfmt ",8);
    wav32(h+16,16);h[20]=1;h[22]=1;wav32(h+24,hz);wav32(h+28,hz*2u);h[32]=2;h[34]=16;
    memcpy(h+36,"data",4);wav32(h+40,n*2u);
    bool ok=fwrite(h,1,sizeof h,f)==sizeof h&&fwrite(samples,2,n,f)==n;
    if(fclose(f)!=0)ok=false;
    return ok;
}
/* Worker must be stopped. No SD I/O is performed while emulating. */
int pmm_capture_save(const char *native_path,const char *output_path){
    if(!cap_native||!cap_output)return 0;
    cap_armed=false;
    bool a=write_wav(native_path,cap_native,cap_n,PMM_NATIVE_HZ);
    bool b=write_wav(output_path,cap_output,cap_o,PMM_OUTPUT_HZ);
    free(cap_native);free(cap_output);cap_native=cap_output=NULL;cap_n=cap_o=0;
    return a&&b?1:-1;
}
void pmm_audio_counts(uint32_t *native,uint32_t *output){portENTER_CRITICAL(&audio_mux);*native=native_samples;*output=output_samples;portEXIT_CRITICAL(&audio_mux);}
void pmm_audio_enable(bool on){portENTER_CRITICAL(&audio_mux);audio_active=on&&audio_ring!=NULL;wr=rd=tail_left=0;primed=false;portEXIT_CRITICAL(&audio_mux);}
bool pmm_audio_active(void){portENTER_CRITICAL(&audio_mux);bool on=audio_active;portEXIT_CRITICAL(&audio_mux);return on;}
bool pmm_audio_pending(void){portENTER_CRITICAL(&audio_mux);bool pending=audio_active&&wr!=rd;portEXIT_CRITICAL(&audio_mux);return pending;}
void pmm_audio_stats(uint32_t *u,uint32_t *d){portENTER_CRITICAL(&audio_mux);*u=underruns;*d=dropped;portEXIT_CRITICAL(&audio_mux);}
size_t pmm_audio_read(int16_t *out,size_t n){
    portENTER_CRITICAL(&audio_mux);size_t got=0;
    unsigned avail=wr-rd;
    if(audio_active && !primed && (avail>=PMM_PREFILL || (avail && !tail_left)))primed=true;
    if(audio_active&&primed){
        if(avail<n&&tail_left){++underruns;primed=false;}
        else{
            /* Clock correction is continuous at the FIR producer, never
             * by deleting or duplicating individual output samples. */
            unsigned consume=avail<n?avail:(unsigned)n;
            for(unsigned i=0;i<consume;i++)out[got++]=audio_ring[(rd+i)&(PMM_RING-1u)];
            rd+=consume;
            if(rd==wr)primed=false;
        }
    }
    memset(out+got,0,(n-got)*sizeof *out);capture_output(out,n);
    portEXIT_CRITICAL(&audio_mux);return got;
}
static bool queue_samples(const int16_t *samples,unsigned n){
    bool loud=false;for(unsigned i=0;i<n;i++)if(samples[i]){loud=true;break;}
    portENTER_CRITICAL(&audio_mux);
    if(audio_active&&(loud||tail_left)){
        if(loud)tail_left=PMM_TAIL;
        else tail_left=tail_left>n?tail_left-n:0;
        unsigned room=PMM_RING-(wr-rd);if(n>room){dropped+=n-room;n=room;}
        for(unsigned i=0;i<n;i++){audio_ring[wr&(PMM_RING-1u)]=samples[i];++wr;}
    }
    portEXIT_CRITICAL(&audio_mux);return loud;
}
bool pmm_core_start(uint8_t *rom,const uint8_t *bios){
    if(core_live||!rom)return false;   /* (TamaNest 2026-12-13: bios may be NULL = PokeMini's free BIOS, which PokeMini_Create loads) */
    pmm_synth=(cl_audio){0};pmm_last_amp=0;
    CommandLineInit();CommandLine.forcefreebios=0;CommandLine.updatertc=2;
    CommandLine.sound=MINX_AUDIO_DIRECTPWM;CommandLine.piezofilter=1;
    CommandLine.lcdmode=LCDMODE_ANALOG;CommandLine.lcdfilter=PokeMini_NoFilter;
    CommandLine.bios_file[0]=0;CommandLine.eeprom_file[0]=0;
    /* Use caller-owned PSRAM ROM without a second 512 KiB allocation. */
    audio_ring=malloc(PMM_RING*sizeof *audio_ring);if(!audio_ring)return false;
    if(!PokeMini_Create(0,2048)){PokeMini_Destroy();free(audio_ring);audio_ring=NULL;return false;}
    core_live=true;
    PM_ROM=rom;PM_ROM_Alloc=0;PM_ROM_Size=PMM_ROM_SIZE;PM_ROM_Mask=PMM_ROM_SIZE-1u;
    NewMulticart();SetMulticart(0);
    if(bios){memcpy(PM_BIOS,bios,PMM_BIOS_SIZE);PokeMini_FreeBIOS=0;}
    PokeMini_SetLCDMode(LCDMODE_ANALOG);
    MinxAudio_ChangeEngine(CommandLine.sound);MinxAudio_ChangeFilter(CommandLine.piezofilter);
    PokeMini_Reset(1);pmm_resample_reset(&resampler);
    /* Fresh sessions retain the original initial host-time setup. From this
     * point on, the virtual clock belongs to the guest, not the host. */
    CommandLine.updatertc=0;
    portENTER_CRITICAL(&audio_mux);underruns=dropped=native_samples=output_samples=0;portEXIT_CRITICAL(&audio_mux);
    return true;
}
void pmm_core_stop(void){pmm_audio_enable(false);if(core_live){PokeMini_Destroy();PM_ROM=NULL;core_live=false;}free(audio_ring);audio_ring=NULL;free(cap_native);free(cap_output);cap_native=cap_output=NULL;cap_armed=false;cap_n=cap_o=0;}
bool pmm_core_restart(void){
    if(!core_live)return false;
    pmm_audio_enable(false);
    /* Native PokeMini soft reset enters the BIOS reset vector (address 2)
     * instead of its cold start vector (0). Keep battery-backed RAM, IO,
     * second counter and EEPROM. Never inject a host timestamp here. */
    CommandLine.updatertc=0;
    PokeMini_Reset(0);pmm_resample_reset(&resampler);pmm_synth=(cl_audio){0};pmm_last_amp=0;
    MinxAudio_ReadPtr=MinxAudio_WritePtr=0;
    return true;
}
void pmm_core_keys(uint8_t mask){if(core_live)for(unsigned i=0;i<8;i++)MinxIO_Keypad((uint8_t)(i+1),!!(mask&(1u<<i)));}
void pmm_core_video(uint8_t *out){if(core_live&&LCDPixelsA)memcpy(out,LCDPixelsA,PMM_PIXELS);else memset(out,0,PMM_PIXELS);}
int pmm_core_frame(uint8_t *out){
    if(!core_live)return -1;
    int cycles=PokeMini_EmulateFrame();if(cycles<=0||cycles>1000000)return -1;
    /* Drain exactly what MINX produced. No stale FIFO reads, no interpolation. */
    unsigned left=(unsigned)(MinxAudio_WritePtr-MinxAudio_ReadPtr)&(unsigned)MinxAudio_FIFOMask;
    int16_t pcm[512],converted[512];bool loud=false;
    portENTER_CRITICAL(&audio_mux);uint32_t step=pmm_rate_step(wr-rd,primed);portEXIT_CRITICAL(&audio_mux);
    while(left){
        unsigned n=left>512u?512u:left,m=0;
        MinxAudio_GetSamplesS16Ch(pcm,(int)n,1);
        for(unsigned i=0;i<n;i++)if(pmm_resample_push(&resampler,pcm[i],step,&converted[m]))++m;
        capture_native(pcm,n);
        portENTER_CRITICAL(&audio_mux);native_samples+=n;output_samples+=m;portEXIT_CRITICAL(&audio_mux);
        if(queue_samples(converted,m))loud=true;
        left-=n;
    }
    pmm_core_video(out);return loud?1:0;
}
/* Structural check for the native chunked state, including the EEPROM in PIO-. */
static uint32_t s_stat_time;                       /* (TamaNest: the board time when the loaded save was made) */
static uint32_t readle(const uint8_t *p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static bool valid_state(const uint8_t *p){
    if(memcmp(p,"PokeMiniStat",12)||readle(p+12)!=0x006b4d50u)return false;
    size_t i=20;bool ee=false;
    while(i+8<=PMM_STATE_SIZE){uint32_t n=readle(p+i+4);
        if(!memcmp(p+i,"END-",4))return !n&&ee;
        if(n>PMM_STATE_SIZE-i-8)return false;
        if(!memcmp(p+i,"PIO-",4))ee=n==8224;
        i+=8+n;
    }return false;
}
bool pmm_core_save(uint8_t *out){if(!core_live)return false;memset(out,0,PMM_STATE_SIZE);return PokeMini_SaveSSStream(out,PMM_STATE_SIZE)&&valid_state(out);}
bool pmm_core_load(uint8_t *in){
    if(!core_live||!valid_state(in))return false;
    /* Restoring the complete guest state must not replace its RTC/EEPROM
     * with the ESP32 clock. In particular, keep BIOS clock configuration. */
    CommandLine.updatertc=0;
    s_stat_time=readle(in+16);                    /* ("PokeMiniStat", state id, the time it was saved) */
    return PokeMini_LoadSSStream(in,PMM_STATE_SIZE)!=0;
}

/* ---- TamaNest 2026-12-31 additions (not part of Rurounik's wrapper) ---- */
#include "MinxLCD.h"
#include "MinxIO.h"
#include "MinxTimers.h"
bool pmm_core_display_on(void){return core_live&&MinxLCD.DisplayOn;}
/* The Pokemon mini's clock: the BIOS keeps the date and time the clock was set (EEPROM 0x1FF9..0x1FFE: year % 100,
 * month, day, hour, minute, second; 0x1FF6..0x1FF8 the seconds counter at that moment, 24 bits; 0x1FFF the sum of
 * 0x1FF6..0x1FFE - from a real BIOS save on the Mac, 2026-12-31): the time = that date + (counter - that value); games stamp their events with that date (Pokemon
 * Breeder mini's RAM holds such records). A game reads that date only when it powers on and then counts on with the
 * counter (Mac, Breeder: its record [counter][date] at RAM 0x1525 follows only the counter). Restoring a save put back
 * the counter as it was when the game was left, so the time the game was closed never passed (a player's pet slept all
 * day). CLOCK SYNC: the counter gets the whole difference to the board time when its 24 bits allow (~194 days); a clock
 * further behind (set to a wrong year) gets the real time since the save, and the date the clock was set moves on by the
 * rest, so the next power-on (RESTART ROM) shows the board time. Forward only. */
static bool s_clock_partly;
bool pmm_core_clock_partly(void){return s_clock_partly;}
uint8_t pmm_core_peek(uint32_t a){return core_live&&a>=0x1000u&&a<0x2000u?PM_RAM[a-0x1000u]:0;}   /* (developer self-test) */
static long days_from_civil(long y,unsigned m,unsigned d){y-=m<=2;const long era=(y>=0?y:y-399)/400;const unsigned yoe=(unsigned)(y-era*400);
    const unsigned doy=(153*(m+(m>2?-3:9))+2)/5+d-1;const unsigned doe=yoe*365+yoe/4-yoe/100+doy;return era*146097+(long)doe-719468;}
static void civil_from_days(long z,long *y,unsigned *m,unsigned *d){z+=719468;const long era=(z>=0?z:z-146096)/146097;const unsigned doe=(unsigned)(z-era*146097);
    const unsigned yoe=(doe-doe/1460+doe/36524-doe/146096)/365;const unsigned doy=doe-(365*yoe+yoe/4-yoe/100);const unsigned mp=(5*doy+2)/153;
    *d=doy-(153*mp+2)/5+1;*m=mp<10?mp+3:mp-9;*y=(long)yoe+era*400+(*m<=2);}
long pmm_core_clock_forward(long now){
    if(!core_live||!EEPROM)return -1;
    uint8_t *t=&EEPROM[0x1FF9],sum=0;
    for(int i=0x1FF6;i<=0x1FFE;i++)sum=(uint8_t)(sum+EEPROM[i]);
    if(sum!=EEPROM[0x1FFF]||t[1]<1||t[1]>12||t[2]<1||t[2]>31||t[3]>23||t[4]>59||t[5]>59)return -1;
    if(!(PMR_SEC_CTRL&1))return -1;               /* (the counter is not running: the clock was never set) */
    const long set=days_from_civil(2000+t[0],t[1],t[2])*86400L+t[3]*3600L+t[4]*60L+t[5];
    const long ref=(long)(EEPROM[0x1FF6]|EEPROM[0x1FF7]<<8|EEPROM[0x1FF8]<<16);
    const long cnt=(long)(MinxTimers.SecTimerCnt&0xFFFFFFu),diff=now-(set+((cnt-ref)&0xFFFFFFL));
    if(diff<60)return 0;                          /* (behind by less than a minute, or ahead: left alone) */
    long real=diff;
    s_clock_partly=real>0xFFFFFFL-cnt;
    if(s_clock_partly){
        real=s_stat_time&&now>(long)s_stat_time?now-(long)s_stat_time:0;
        if(real>diff)real=diff;
        if(real>0xFFFFFFL-cnt)real=0xFFFFFFL-cnt;
    }
    const long rest=diff-real;
    if(rest>0){                                   /* the date the clock was set moves on */
        const long ns=set+rest;long y;unsigned m,d;civil_from_days(ns/86400L,&y,&m,&d);
        if(y<2000||y>2099)return -1;
        const long sec=ns%86400L;
        t[0]=(uint8_t)(y-2000);t[1]=(uint8_t)m;t[2]=(uint8_t)d;t[3]=(uint8_t)(sec/3600);t[4]=(uint8_t)(sec/60%60);t[5]=(uint8_t)(sec%60);
        sum=0;for(int i=0x1FF6;i<=0x1FFE;i++)sum=(uint8_t)(sum+EEPROM[i]);EEPROM[0x1FFF]=sum;
    }
    MinxTimers.SecTimerCnt+=(uint32_t)real;
    return diff;
}

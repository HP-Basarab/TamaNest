/* SPDX-License-Identifier: GPL-3.0-or-later
 * Included from dmc_session.inc. The UI owns the paused guest exactly as in
 * the Bank. Do not run a socket on the ESP-NOW or emulator task. */
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_ws.h"
#include "esp_crt_bundle.h"
static void dc_net_big(int x,int y,const char *s)
{
    int w=(int)strlen(s)*16;
    if(x<0)x=(VL-w)/2;
    /* Double the existing 8x8 font in place, bottom-right first. */
    vlcd_text(x,y,s,2);
    for(int r=7;r>=0;r--) for(int j=w/2-1;j>=0;j--){
        uint8_t c=s_vlcd[(y+r)*VL+x+j];
        vlcd_rect(x+j*2,y+r*2,2,2,c);
    }
}
/* (TamaNest 2027-01-01) the ONLINE screens in TamaNest's menu style: title band with the Wi-Fi icon, the big word in a
 * box, a status line in the small font and the key hint at the bottom. Rurounik's texts are kept; a key hint can come
 * after three spaces in the title or the bottom line ("ONLINE   C BACK", "WAITING   C BACK") or be the whole bottom line
 * ("C  CANCEL"); it is shown as "C:BACK". */
static void dc_net_hint(char *dst,size_t n,const char *s)
{
    while(*s==' ')s++;
    if(!s[0]){dst[0]=0;return;}
    int k=0;
    if(s[1]==' '){                      /* "C  CANCEL" -> "C:CANCEL" */
        k=snprintf(dst,n,"%c:",s[0]);
        s++; while(*s==' ')s++;
    }
    snprintf(dst+k,n-k,"%s",s);
}
static bool dc_net_is_hint(const char *s)
{
    return (s[0]=='A'||s[0]=='B'||s[0]=='C') && s[1]==' ';
}
static void dc_net_card(const char *title,const char *big,const char *bottom)
{
    char t[24],status[32]="",hint[24]="",tmp[40];
    snprintf(tmp,sizeof tmp,"%s",title);
    char *sp=strstr(tmp,"   ");
    if(sp){*sp=0;dc_net_hint(hint,sizeof hint,sp+3);}
    if(strlen(tmp)<=17)snprintf(t,sizeof t,IC_WIFI " %s",tmp); else snprintf(t,sizeof t,"%.19s",tmp);   /* (TamaNest: long titles without the icon) */
#if TL_DEVLOG
    ESP_LOGI(TAG,"ONLINE screen: %s | %s | %s",title,big?big:"",bottom?bottom:"");
#endif
    snprintf(tmp,sizeof tmp,"%s",bottom?bottom:"");
    sp=strstr(tmp,"   ");
    if(sp){*sp=0;dc_net_hint(hint,sizeof hint,sp+3);snprintf(status,sizeof status,"%s",tmp);}
    else if(dc_net_is_hint(tmp))dc_net_hint(hint,sizeof hint,tmp);
    else snprintf(status,sizeof status,"%s",tmp);
    vlcd_clear(0);
    vlcd_title(t);
    vlcd_rect(6,50,VL-12,44,1);
    dc_net_big(-1,64,big);
    if(status[0])vlcd_text_small_center(104,status,2);
    if(hint[0])vlcd_text_center(134,hint,1);
    vlcd_clock();vlcd_battery();
    vlcd_present();
}
static bool dc_net_cancel(void)
{
    return (keys_poll()&4) || s_low_exit || s_power_req ||
      (s_bat_pct>=0 && s_bat_pct<=LOW_BAT_PCT && !s_bat_chg && !s_low_ack);
}
/* A moves focus and B selects. C backs out. One hit per touch, even if
 * the finger remains on the panel while changing screens. */
static const char *u4_title(char mode)
{
    switch(mode){
    case 'g':return "4U GREETING";
    case 'r':return "4U RECEIVE";
    case 'd':return "4U DRESS UP";
    case 's':case 'l':return "4U DRESS UP 2";
    case 'a':case 'm':return "4U PROPOSE";
    case 'p':return "4U PHOTO";
    default:return "4U EXCHANGE";
    }
}
/* (TamaNest 2027-01-01) the room code: six digits like the Gotchi Points editor, then OK. A = next, B = +1 on a digit
 * (hold to repeat) or JOIN on OK, C = back. Leading zeroes count. */
static void dc_net_code_draw(const char *title,const int d[6],int k)
{
    vlcd_clear(0);
    vlcd_title(title);
    vlcd_text_small_center(46,"YOUR FRIEND'S ROOM CODE",1);
    const int x0=(VL-6*14)/2,y=62;
    for(int i=0;i<6;i++){
        char ch[2]={(char)('0'+d[i]),0};
        int x=x0+i*14;
        vlcd_rect(x,y-3,12,14,i==k?3:1);
        vlcd_text(x+2,y,ch,2);
        if(i==k)vlcd_rect(x+1,y+12,10,1,2);
    }
    const int ox=(VL-44)/2,oy=86;
    vlcd_rect(ox,oy,44,14,k==6?3:1);
    if(k==6)vlcd_frame(ox,oy,44,14,2);
    vlcd_text_center(oy+3,"JOIN",2);
    vlcd_text_center(134,k==6?"B:JOIN C:BACK":"A:NEXT B:+1",1);
    vlcd_clock();vlcd_battery();
    vlcd_present();
}
static bool dc_net_code(const char *title,char pin[7])
{
    int d[6]={0},k=0;
    int64_t held_t=0,last_rep=0,end=esp_timer_get_time()+180000000;
    bool held=false,redraw=true;
    while(keys_poll()&7)vTaskDelay(pdMS_TO_TICKS(10));
    while(esp_timer_get_time()<end && !s_power_req && !s_low_exit){
        if(redraw){redraw=false;dc_net_code_draw(title,d,k);}
        uint8_t down=keys_poll();
        int64_t now=esp_timer_get_time();
        if(down&4)return false;
        if(down&1){k=(k+1)%7;redraw=true;}
        bool inc=false;
        if(down&2){
            if(k==6){for(int i=0;i<6;i++)pin[i]=(char)('0'+d[i]);pin[6]=0;return true;}
            inc=true;held=true;held_t=now;last_rep=now;
        }else if(held && (s_keys&2) && now-held_t>400000 && now-last_rep>150000){inc=true;last_rep=now;}
        else if(held && !(s_keys&2))held=false;
        if(inc && k<6){d[k]=(d[k]+1)%10;redraw=true;}
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return false;
}
static bool dc_net_choose(char pin[7],uint8_t mode)
{
    // P's assigns roles and the room size in its own PLAY menu.
    if(mode>='2' && mode<='4')return true;
    pin[0]=0;
#if TL_AUTOTEST == 21
    if(s_net_auto){if(s_net_auto=='H'){s_net_auto_b=true;return true;}}
#endif
    const char *title=mode=='Z'?"MEETS / ON ONLINE":
                    mode==DMC_PORT_PEN?"PENDULUM ONLINE":
                    mode==DMC_PORT_COLOR?"DIGIMON ONLINE":
                    mode>='a' && mode<='z'?u4_title(mode):
                    mode=='U'?"P'S + iD L PLAY":
                    mode=='B'?"P'S+iD L PROPOSE":
                    mode=='X'?"iD / iD L + COLOR":
                    mode=='Y'?"iD + HEXAGONTCHI":
                    mode=='S'?"P'S ITEM: GIVE":
                    mode=='N'?"P'S ITEM: RECEIVE":
                    mode=='A'?"P'S PROPOSE":
                    mode=='O'?"VISIT: WELCOME":
                    mode=='Q'?"P'S GOODBYE":
                    mode=='H'?"HEXAGONTCHI":
                    mode=='I'||mode=='V'?"iD ONLINE":
                    mode=='L'?"iD L PLAY ONLINE":
                    mode=='F'?"iD L PHOTO ONLINE":
                    mode=='G'||mode=='R'?"iD L ITEM ONLINE":
                    mode=='M'?"iD L PROPOSE":"PLUS COLOR ONLINE";
    char t[32];
    if(strlen(title)<=17)snprintf(t,sizeof t,IC_WIFI " %s",title); else snprintf(t,sizeof t,"%s",title);
    static const char *const items[2]={IC_PLUS " HOST: MAKE A ROOM",IC_KEYB " JOIN: TYPE A CODE"};
    while(!s_power_req && !s_low_exit){
        if(mode!='W'){
            const int r=run_list(t,items,2,0);
            if(r<0)return false;
            if(r==0){pin[0]=0;return true;}
        }
        if(dc_net_code(t,pin))return true;
        if(mode=='W')return false;
    }
    return false;
}
static bool dc_net_send(esp_transport_handle_t ws,char *p,int n)
{
    /* IDF masks the bytes in place before restoring them. Always use RAM. */
    return esp_transport_ws_send_raw(ws,WS_TRANSPORT_OPCODES_FIN|WS_TRANSPORT_OPCODES_TEXT,
                                     p,n,2000)==n;
}
enum { DC_BINARY=2 }; // WebSocket binary data opcode
static int dc_net_frame(esp_transport_handle_t ws,char *p,int cap,bool *binary)
{
    int m=esp_transport_poll_read(ws,18);
    if(m<=0)return m;
    int n=esp_transport_read(ws,p,cap,1500);
    /* With control propagation off the IDF answers ping and consumes pong
     * internally. Both return zero with a cleared frame header. */
    if(n==0 && esp_transport_ws_get_read_opcode(ws)==WS_TRANSPORT_OPCODES_NONE)return 0;
    if(n<1)return -1;
    int size=esp_transport_ws_get_read_payload_len(ws);
    int op=esp_transport_ws_get_read_opcode(ws);
    if(size<n || size>cap || !esp_transport_ws_get_fin_flag(ws) ||
       (op!=WS_TRANSPORT_OPCODES_TEXT && !(binary && op==DC_BINARY)))return -1;
    if(binary)*binary=op==DC_BINARY;
    while(n<size){
        m=esp_transport_read(ws,p+n,size-n,1500);
        if(m<=0)return -1;
        n+=m;
    }
    p[n]=0;
    return n;
}
static int dc_net_read(esp_transport_handle_t ws,char *p,int cap)
{
    return dc_net_frame(ws,p,cap,NULL);
}
static const char *dc_net_exchange(esp_transport_handle_t ws,void *context,const char *pin)
{
    DcBattle *b=context;
    char in[34],out[34];
    bool paired=false,asked=false,code=false;
    int64_t until=esp_timer_get_time()+12000000;
    while(!b->done){
        if(esp_timer_get_time()>=until)return "TIMEOUT";
        if(dc_net_cancel()){
            out[0]='X';dc_net_send(ws,out,1);return "CANCELLED";
        }
        if(paired && !asked && !b->started && (s_keys&2)){
            out[0]='B';
            if(!dc_net_send(ws,out,1))return "LINK FAILED";
            asked=true;
        }
        int n=dc_net_read(ws,in,33);
        if(n<0)return "DISCONNECTED";
        if(!n)continue;
        if(n==7 && *in=='C' && !pin[0] && !code && !paired){
            for(int j=1;j<=6;j++)if(in[j]<'0'||in[j]>'9')return "BAD CODE";
            code=true;
            dc_net_card("ROOM CODE",in+1,"WAITING   C BACK");
            until=esp_timer_get_time()+93000000;
        }else if(n==1 && *in=='R' && !paired && (code||pin[0])){
            paired=true;
            dc_net_card("CONNECTED","B START","C  CANCEL");
            until=esp_timer_get_time()+34000000;
        }else{
            if(n==1 && *in=='E')return "SYNC ERROR";
            if(n==1 && *in=='X')return "ROOM CLOSED";
            if(!paired)return "LINK FAILED";
            if(!b->started){
                dc_net_card("ONLINE","BATTLE","SYNCING");
                until=esp_timer_get_time()+19000000;
            }
            int send=dc_net_step(b,in,n,out);
            if(send<0)return "SYNC ERROR";
            if(send && !dc_net_send(ws,out,send))return "LINK FAILED";
        }
    }
    return NULL;
}
#include "esp_tls.h"
#include <stdio.h>
#ifndef DC_ROOM_HOST   /* (TamaNest 2026-12-31: main.c gives online_host(), which our website can change) */
#define DC_ROOM_HOST "tamanest-link.tamanest.workers.dev"
#endif
static char dc_net_detail[21];
#ifdef TN_PLUS_TASK
#include "psa/crypto.h"
static const char colour_tls_ram[]="TLS LOW RAM 008D";
#endif
static void dc_net_diagnose(char dst[21],esp_err_t e,esp_err_t tls,int code,int flags,int status)
{
    if(status==404)strcpy(dst,"CODE OR MODE");
    else if(status==429)strcpy(dst,"TRY LATER");
    else if(status==503)strcpy(dst,"ROOM BUSY");
    else if(flags)snprintf(dst,21,"CERT %04X",(unsigned)flags&65535u);
    else if(tls==ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME)strcpy(dst,"DNS FAILED");
    else if(tls==ESP_ERR_ESP_TLS_FAILED_CONNECT_TO_HOST)strcpy(dst,"TCP CONNECT");
    else if(tls==ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT || e==ESP_ERR_TIMEOUT)strcpy(dst,"NET TIMEOUT");
    else if(e==ESP_ERR_NO_MEM || tls==ESP_ERR_NO_MEM)strcpy(dst,"NET LOW MEMORY");
    else if(code)snprintf(dst,21,"TLS %04X",(unsigned)(code<0?0u-(unsigned)code:(unsigned)code)&65535u);
    else if(tls>0)snprintf(dst,21,"NET %04X",(unsigned)tls&65535u);
    else if(status>0 && status!=101)snprintf(dst,21,"HTTP %d",status);
    else snprintf(dst,21,"LINK %04X",(unsigned)e&65535u);
    ESP_LOGW(TAG,"[R85] %s e=%x tls=%x code=%d flags=%x status=%d",dst,(unsigned)e,
             (unsigned)tls,code,(unsigned)flags,status);
}


#ifdef ESP_PLATFORM
/* The color Tamagotchi buffer is idle in DMC. Guarantee a replacement
 * BEFORE yielding it to Wi-Fi, so a fragmented heap cannot force a reset.
 * Never release DMC's own buffers or touch another active emulator. */
static bool dc_borrowed;
static void dc_net_memory(Dmc *d)
{
    if(!d || d!=dc_guest || dc_state()!=DC_PAUSED || !s_dmc_active || dc_borrowed ||
       s_emu || s_t18 || s_cls || s_emu_lent || s_bt_lent || !s_emu_buf ||
       !esp_ptr_internal(s_emu_buf))return;
    portal_prepare();
    Emu *alternate=heap_caps_calloc(1,sizeof(Emu),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!alternate)return;
    Emu *idle=s_emu_buf;
    s_emu_buf=alternate;
    heap_caps_free(idle);
    dc_borrowed=true;
}
static void dc_net_return(void)
{
    if(!dc_borrowed || !s_emu_buf || s_emu || s_t18 || s_cls || s_emu_lent || s_bt_lent)return;
    MENU_BAND(false);   /* (TamaNest 2027-01-01) the ONLINE screens' menu send buffer (15 KB) sat inside the space */
    for(int i=0;i<5;i++){
        Emu *fast=heap_caps_calloc(1,sizeof(Emu),MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
        if(fast){
            Emu *old=s_emu_buf;
            s_emu_buf=fast;
            heap_caps_free(old);
            dc_borrowed=false;
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(60));
    }
    ESP_LOGW(TAG,"[R85] idle emulator buffer kept in PSRAM");
}
#endif
#ifdef ESP_PLATFORM
/* TLS negotiation gets its own internal stack. Do not access the transport
 * or release the job on the UI stack until the connect call has returned. */
typedef struct {
    esp_transport_handle_t ws;
    int result;
    uint32_t finished;
    bool parked;
} DcDial;
static void dc_net_dial_task(void *arg)
{
    DcDial *job=(DcDial *)arg;
    job->result=esp_transport_connect(job->ws,DC_ROOM_HOST,443,15000);
    bool parked=job->parked;
    __atomic_store_n(&job->finished,1,__ATOMIC_RELEASE);
    if(!parked)vTaskDelete(NULL);
}
#endif
typedef const char *(*RoomExchange)(esp_transport_handle_t,void *,const char *);
static const char *dc_net_room(uint8_t mode,const char *pin,void *context,RoomExchange exchange)
{
#ifdef TN_4U_TASK
    if(u4_returning(mode))dc_net_card(u4_title(mode),"REJOIN","CONNECTING   C BACK");
    else
#endif
    dc_net_card("ONLINE",pin[0]?"JOIN":"HOST","CONNECTING   C BACK");
    esp_transport_handle_t ssl=esp_transport_ssl_init();
    if(!ssl)return "TLS LOW MEMORY";
    esp_transport_ssl_crt_bundle_attach(ssl,esp_crt_bundle_attach);
    esp_transport_ssl_set_addr_family(ssl,ESP_TLS_AF_INET);
    esp_transport_handle_t ws=esp_transport_ws_init(ssl);
    const char *error="WSS LOW MEMORY";
    if(ws){
        /* Register in the upgrade. Never log the PIN or put it in the URL. */
        char header[64];
        bool four=mode>='a' && mode<='z';
        bool ps=strchr("WSNAOQ",mode)!=NULL || (mode>='2' && mode<='4');
        bool stream=strchr("IVLGRFMUB",mode)!=NULL;
#ifdef TN_4U_TASK
        if(four && u4_returning(mode))
            snprintf(header,sizeof header,"X-TamaNest: VZ%c%.6s%.32s\r\n",mode,pin,u4_dress.key);
        else
#endif
        snprintf(header,sizeof header,"X-TamaNest: %s%c%c%.6s\r\n",four?"V":stream?"9":ps?"P":"",pin[0]?'J':'H',four?'n':mode,pin);
        bool battle=mode==DMC_PORT_COLOR || mode==DMC_PORT_PEN;
        esp_transport_ws_set_path(ws,mode=='Z'?"/meets":battle?"/battle":four?"/4u":stream?"/id":ps?"/ps":"/plus-color");
        if(esp_transport_ws_set_headers(ws,header)!=ESP_OK)goto cleanup;
        int rc;
#ifdef ESP_PLATFORM
        DcDial job={.ws=ws};
#ifdef TN_PLUS_TASK
        // The Plus guest is between frames. Reuse its 16 KiB stack for TLS.
        if(!battle && mode!='Z'){
            job.parked=true;
            plus_dispatch(dc_net_dial_task,&job);
        }else
#endif
        if(xTaskCreate(dc_net_dial_task,"dc_tls",12288,&job,5,NULL)!=pdPASS)goto cleanup;
        bool cancel=false;
        while(!__atomic_load_n(&job.finished,__ATOMIC_ACQUIRE)){
            if(!cancel && dc_net_cancel()){
                cancel=true;
                dc_net_card("ONLINE","CANCEL","CLOSING");
            }
            vTaskDelay(pdMS_TO_TICKS(10)?pdMS_TO_TICKS(10):1);
        }
        if(cancel){error="CANCELLED";goto cleanup;}
        rc=job.result;
#else
        rc=esp_transport_connect(ws,DC_ROOM_HOST,443,15000);
#endif
        if(rc==0){
            error=exchange(ws,context,pin);
        }else{
            int code=0,flags=0;
            esp_err_t e=esp_tls_get_and_clear_last_error(esp_transport_get_error_handle(ssl),&code,&flags);
            int status=esp_transport_ws_get_upgrade_request_status(ws);
            dc_net_diagnose(dc_net_detail,rc,e,code,flags,status);
            error=dc_net_detail;
#ifdef TN_4U_TASK
            if(four){
                if(status==404)error=u4_returning(mode)?"RETURN EXPIRED":"ROOM NOT FOUND";
                if(status==409)error="ROOM IN USE";
                if(status==410)error="ROOM EXPIRED";
                if(status==412)error="UPDATE BOTH TO R99";
            }
#endif
#ifdef TN_PLUS_TASK
            if(!battle && status<=0 && !flags &&
               (code==PSA_ERROR_INSUFFICIENT_MEMORY || code==-PSA_ERROR_INSUFFICIENT_MEMORY)){
                ESP_LOGW(TAG,"[R91] TLS %d internal=%u largest=%u psram=%u",code,
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
                    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
                error=colour_tls_ram;
            }
#endif
        }
cleanup:
        esp_transport_close(ws);
        esp_transport_destroy(ws);
    }
    esp_transport_destroy(ssl);
    return error;
}
static const char *dc_net_connect(Dmc *d,uint8_t mode,const char *pin)
{
    DcBattle b={.guest=d,.mode=mode};
    const char *error="WI-FI FAILED";
    dc_release_keys();
    dc_net_card("ONLINE","WI-FI","CONNECTING");
#ifdef ESP_PLATFORM
    dc_net_memory(d);
    ESP_LOGW(TAG,"[R85] Wi-Fi begin free=%u largest=%u psram=%u loan=%d",
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),dc_borrowed);
#endif
    g_wifi_lean=true;
    esp_err_t e=wifi_connect(s_wifi_ssid,s_wifi_pass,12000,&error);
    g_wifi_lean=false;
    if(e==ESP_OK){online_host_refresh();error=dc_net_room(mode,pin,&b,dc_net_exchange);}   /* (TamaNest: online_host_refresh) */
    wifi_off();
#ifdef ESP_PLATFORM
    dc_net_return();
    ESP_LOGW(TAG,"[R85] %s, UI stack min %u",error?error:"battle confirmed",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
    return error;
}
static void dc_net_menu(Dmc *d)
{
    DmcPins port=dmc_pins(d);
    if(!dc_net_port(port))return;
    char pin[7]={0};
    if(!dc_net_choose(pin,port.service))return;
    wifi_creds_load();
    wifi_txt_import();
    const char *error="SET WI-FI FIRST";
    if(s_wifi_ssid[0])error="NOT READY";
    if(s_wifi_ssid[0] && dmc_online_checkpoint(d,false)){
        error=dc_net_connect(d,port.service,pin);
        if(error && !dmc_online_checkpoint(d,true))error="RESTORE FAILED";
    }
    if(error){
        dc_net_card("ONLINE   C BACK","ERROR",error);
        int64_t until=esp_timer_get_time()+20000000;
        while(esp_timer_get_time()<until && !keys_poll() && !s_power_req)vTaskDelay(pdMS_TO_TICKS(10)?pdMS_TO_TICKS(10):1);
    }
}

/* (TamaNest 2026-12-31) Release builds without the Digivice emulator (digivice.cpp, Rurounik R71-R78): only what the
 * ROM list needs to recognise a Digivice file (so it can be hidden, as before) and the contact hooks of the shared
 * Digimon battle link, which never see a Digivice here. The fingerprints, edition marker offsets and titles are
 * Rurounik's, copied from digivice.cpp. */
#include "digivice.h"

typedef uint32_t U;
static const U D3 = 0xa200e800, ARK = 0x57a3df88, WHITE = 0x927c6fbd;

DvModel dv_model(U fp) {
    return fp == D3 ? DV_D3 : fp == ARK ? DV_ARK : fp == WHITE ? DV_25 : DV_UNKNOWN;
}
U dv_edition(FILE *f, DvModel m) {
    if (!f || (m != DV_D3 && m != DV_ARK)) return 0;
    U v = 0;
    if (fseek(f, m == DV_D3 ? 0x140074 : 0x172074, SEEK_SET) || fread(&v, 4, 1, f) != 1) return ~0u;
    return v;
}
const char *dv_title(DvModel m, U v) {
    if (m == DV_D3) return v == 0 ? "D-3 DAISUKE" : v == 0x19484f3d ? "D-3 KEN" : v == 0xc47e2839 ? "D-3 PAILDRAMON" : "D-3 COLOR";
    if (m == DV_ARK) return v == 0x7fb42512 ? "D-ARK BLUE" : v == 0x25139b43 ? "D-ARK RED" : "D-ARK COLOR";
    return m == DV_25 ? "DIGIVICE 25TH" : "DIGIVICE";
}
bool dv_contact_read(Digivice *d, uint8_t service, uint8_t bytes[DMC_PACKET]) { (void)d; (void)service; (void)bytes; return false; }
bool dv_contact_write(Digivice *d, uint8_t service, const uint8_t bytes[DMC_PACKET]) { (void)d; (void)service; (void)bytes; return false; }

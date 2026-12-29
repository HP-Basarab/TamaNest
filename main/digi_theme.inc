/* SPDX-License-Identifier: GPL-3.0-or-later
 * TamaNest 2026-12-29: Digimon Bank colours from the menu THEME (owner), or Rurounik's ORIGINAL look (his request:
 * keep it as an option). Included after digi_screen.inc. The roles stay his: INK = page background (and the text on a
 * filled accent button), NIGHT = header band, FACE / EDGE = card face and frame, DARK = footer and boxes, LABEL = quiet
 * text, ICE = main text; MINT (BANK), GOLD (DEX, focus), ROSE (delete), BLUE (DP), TEAL (selected card), VIOLET (player).
 * base = the theme's own colour (its light tone), so DARK MODE gets the theme's hue too, not only its background. */
static uint16_t db_mix(uint16_t a, uint16_t b, int pct)             /* a towards b by pct % */
{
    const int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31, br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)(((ar + (br - ar) * pct / 100) << 11) | ((ag + (bg - ag) * pct / 100) << 5) | (ab + (bb - ab) * pct / 100));
}
static int db_luma(uint16_t c) { return ((c >> 11) & 31) * 2 + ((c >> 5) & 63) * 2 + (c & 31); }
static void db_theme_apply(bool original, uint16_t base)
{
    if (original) { memcpy(db_pal, db_original, sizeof db_pal); ESP_LOGI(TAG, "Digimon Bank colours: ORIGINAL"); return; }
    const uint16_t bg = PAL[0], mid = PAL[1], txt = PAL[2], hi = PAL[3];
    const bool light = db_luma(bg) > db_luma(txt);
    db_pal[DBC_INK] = bg;
    db_pal[DBC_DARK] = db_mix(bg, txt, 6);
    db_pal[DBC_NIGHT] = db_mix(bg, mid, light ? 55 : 45);
    db_pal[DBC_FACE] = hi;
    db_pal[DBC_EDGE] = mid;
    db_pal[DBC_LABEL] = db_mix(mid, txt, 45);
    db_pal[DBC_ICE] = txt;
    if (light) {        /* accents darker than the background, so its colour reads on them */
        db_pal[DBC_MINT] = db_mix(base, txt, 62);                       /* BANK: the theme's own colour, deepened */
        db_pal[DBC_GOLD] = db_mix(db_original[DBC_GOLD], txt, 72);      /* DEX / focus: a deep gold, to tell it apart */
        db_pal[DBC_ROSE] = db_mix(db_original[DBC_ROSE], txt, 60);
        db_pal[DBC_BLUE] = db_mix(db_original[DBC_BLUE], txt, 68);
        db_pal[DBC_VIOLET] = db_mix(db_original[DBC_VIOLET], txt, 68);
        db_pal[DBC_TEAL] = db_mix(hi, mid, 50);
    } else {            /* DARK MODE: light accents in the theme's hue */
        db_pal[DBC_MINT] = base;
        db_pal[DBC_GOLD] = db_mix(db_original[DBC_GOLD], base, 55);
        db_pal[DBC_ROSE] = db_mix(db_original[DBC_ROSE], base, 45);
        db_pal[DBC_BLUE] = db_mix(db_original[DBC_BLUE], base, 45);
        db_pal[DBC_VIOLET] = db_mix(db_original[DBC_VIOLET], base, 45);
        db_pal[DBC_TEAL] = db_mix(hi, base, 22);
    }
    ESP_LOGI(TAG, "Digimon Bank colours: theme (background %04x, text %04x, theme colour %04x)", db_pal[DBC_INK], db_pal[DBC_ICE], base);
}

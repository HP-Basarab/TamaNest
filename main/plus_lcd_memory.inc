// SPDX-License-Identifier: GPL-3.0-or-later
// Shared by the LCD and AMOLED builds. Keep the historic include path for
// incremental installs. The UI parks the guest, drains presentation and
// waits for saves before borrowing the internal allocation for Wi-Fi/TLS.
static bool colour_external;

static bool colour_move(uint32_t caps)
{
    Emu *old=s_emu;
#ifdef TN_ID_TASK
    if(!s_date_plus && !id_kind && !(old && (old->dev.nfc_pn512 || tc_is_mix(old))))return false;
#else
    if(!s_date_plus)return false;
#endif
    if(!old || old!=s_emu_buf || !s_emu_parked || s_present_on ||
       s_emu_lent || s_bt_lent || s_snap_req || s_save_hold || irl_plus)return false;
    // (TamaNest 2027-01-01) look first: a request that cannot be met is logged as a memory problem
    if(heap_caps_get_largest_free_block(caps|MALLOC_CAP_8BIT)<sizeof(Emu))return false;
    Emu *next=heap_caps_malloc(sizeof(*next),caps|MALLOC_CAP_8BIT);
    if(!next)return false;
    memcpy(next,old,sizeof(*next));
    // The colour interpreter can fetch instructions from guest RAM. Its
    // current window and date pointer may refer to the old allocation.
    // ROM, overlay slots and LCD GRAM have independent allocations.
    uintptr_t delta=(uintptr_t)old->fw_ptr-(uintptr_t)old;
    if(delta<sizeof(*old))next->fw_ptr=(const uint8_t *)next+delta;
    delta=(uintptr_t)s_date-(uintptr_t)old;
    if(delta<sizeof(*old))s_date=(uint8_t *)next+delta;
    s_emu_buf=next;
    s_emu=next;
    if(caps&MALLOC_CAP_SPIRAM)s_lent_base=(uintptr_t)old;   /* (TamaNest: for lent_space_log) */
    heap_caps_free(old);
    return true;
}
static void colour_net_prepare(void *arg)   /* (TamaNest 2027-01-01) runs on the colour task */
{
    (void)arg;
    wifi_task_prepare();
}
static void colour_reserve(void)
{
    // (TamaNest 2027-01-01) TLS runs on the colour task (plus_dispatch). lwIP makes that task's socket semaphore
    // (84 + 2 x 12 bytes) on its first socket call and keeps it until the task ends: make it now, while the guest
    // still fills the internal block, or it lands in the space the guest leaves and the guest cannot move back.
    if(esp_ptr_internal(s_emu)){
        if(xTaskGetCurrentTaskHandle()==s_emu_task_h)wifi_task_prepare();   /* (R102+: net_prepare runs on it) */
        else{plus_dispatch(colour_net_prepare,NULL);plus_sync();}
    }
    if(esp_ptr_internal(s_emu))
        colour_external=colour_move(MALLOC_CAP_SPIRAM);
    ESP_LOGW(TAG,"[R91] before Wi-Fi: moved=%d internal=%u largest=%u external=%u",
        colour_external,(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}
static void colour_restore(void)
{
    if(!colour_external)return;
    for(unsigned i=0;i<8;i++){
        if(colour_move(MALLOC_CAP_INTERNAL)){
            colour_external=false;
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    // A fragmented heap cannot cost the user the current game.
    ESP_LOGW(TAG,"[R91] keeping the running guest in PSRAM");
#if TL_DEVLOG
    lent_space_log();   /* (TamaNest 2027-01-01) what stops the block coming back */
#endif
}

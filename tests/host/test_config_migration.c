/* Settings saved by older firmware still load; every device gets its own
 * random Wi-Fi password instead of the old shared factory one. */
#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include "vault_config.c"
static int valid_random_pass(const char *p) {
    if (strlen(p) != 19) return 0;
    for (int i = 0; i < 19; i++) {
        if (i % 5 == 4) { if (p[i] != '-') return 0; continue; }
        if (!strchr("abcdefghjkmnpqrstuvwxyz23456789", p[i])) return 0;
    }
    return 1;
}
static void reload(vault_config_t *cfg) {
    s_inited = false;
    assert(vault_config_init() == ESP_OK);
    vault_config_get(cfg);
}
int main(void) {
    assert(VAULT_CONFIG_LEGACY_SIZE < VAULT_CONFIG_PRE_BLE_SIZE && VAULT_CONFIG_PRE_BLE_SIZE < sizeof(vault_config_t));
    vault_config_t old;set_defaults(&old);
    strcpy(old.wifi_ssid,"Saved SSID");old.auto_lock_sec=120;old.lcd_rotation=90;old.usb_read_only=true;
    old.ble_enabled=true;old.lcd_hide_wifi=true;
    /* 1.1.x blob that still has the shared factory password. */
    assert(nvs_set_blob(0,"config_v1",&old,VAULT_CONFIG_LEGACY_SIZE)==ESP_OK);
    vault_config_t cfg;reload(&cfg);
    assert(!strcmp(cfg.wifi_ssid,"Saved SSID") && cfg.auto_lock_sec==120 && cfg.lcd_rotation==90 && !cfg.usb_read_only);
    assert(!cfg.ble_enabled && !cfg.lcd_hide_wifi);
    assert(strcmp(cfg.wifi_pass,VAULT_DEFAULT_PASS) && valid_random_pass(cfg.wifi_pass));
    /* The new password was saved at once, so it survives a restart. */
    char first[65];strcpy(first,cfg.wifi_pass);
    reload(&cfg);assert(!strcmp(cfg.wifi_pass,first) && !strcmp(cfg.wifi_ssid,"Saved SSID"));
    cfg.usb_read_only=true;assert(vault_config_save(&cfg)==ESP_OK);
    reload(&cfg);assert(cfg.usb_read_only && !strcmp(cfg.wifi_ssid,"Saved SSID"));
    /* Blob from a build between 1.1.0 and this one, with a user-chosen password: kept; new fields default off. */
    set_defaults(&old);strcpy(old.wifi_pass,"my own pass");old.usb_read_only=true;old.ble_enabled=true;
    assert(nvs_set_blob(0,"config_v1",&old,VAULT_CONFIG_PRE_BLE_SIZE)==ESP_OK);
    reload(&cfg);assert(!strcmp(cfg.wifi_pass,"my own pass") && cfg.usb_read_only && !cfg.ble_enabled && !cfg.lcd_hide_wifi);
    /* Current layout round-trips the new fields. */
    cfg.ble_enabled=true;cfg.lcd_hide_wifi=true;assert(vault_config_save(&cfg)==ESP_OK);
    reload(&cfg);assert(cfg.ble_enabled && cfg.lcd_hide_wifi);
    /* The factory password can never be saved again. */
    strcpy(cfg.wifi_pass,VAULT_DEFAULT_PASS);assert(vault_config_validate(&cfg)==ESP_ERR_INVALID_ARG);
    assert(vault_config_save(&cfg)==ESP_ERR_INVALID_ARG);
    /* Reset gives a fresh random password, not the factory one. */
    assert(vault_config_reset_defaults()==ESP_OK);reload(&cfg);
    assert(valid_random_pass(cfg.wifi_pass) && !cfg.ble_enabled);
    /* A current record that is unreadable or invalid is not a missing record. */
    extern int host_config_read_error;
    host_config_read_error=ESP_ERR_NVS_TYPE_MISMATCH;s_inited=false;
    assert(vault_config_init()==ESP_ERR_NVS_TYPE_MISMATCH && !s_inited);
    host_config_read_error=0;
    old=cfg;memset(old.wifi_pass,'x',sizeof(old.wifi_pass));
    assert(nvs_set_blob(0,"config_v1",&old,sizeof(old))==ESP_OK);
    assert(vault_config_init()==ESP_ERR_INVALID_ARG && !s_inited);
    assert(nvs_set_blob(0,"config_v1",&cfg,sizeof(cfg))==ESP_OK);reload(&cfg);
    /* Configuration migration must not continue if its new state cannot be saved. */
    extern int host_commit_fail;
    set_defaults(&old);
    assert(nvs_set_blob(0,"config_v1",&old,VAULT_CONFIG_LEGACY_SIZE)==ESP_OK);
    host_commit_fail=1;s_inited=false;
    assert(vault_config_init()!=ESP_OK && !s_inited);
    host_commit_fail=0;reload(&cfg);
    /* Passwords are distinct and use every symbol. */
    char seen[256]={0},prev[65]="";
    for (int i=0;i<400;i++){char p[65];vault_config_random_wifi_pass(p);assert(valid_random_pass(p)&&strcmp(p,prev));
        for(int j=0;p[j];j++)seen[(unsigned char)p[j]]=1;strcpy(prev,p);}
    for (const char *c="abcdefghjkmnpqrstuvwxyz23456789";*c;c++) assert(seen[(unsigned char)*c]);
    puts("Settings checks passed (older settings blobs load; per-device random Wi-Fi password replaces the factory one; new fields persist)");
    return 0;
}

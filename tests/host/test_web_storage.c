#include <assert.h>
#include "nvs.h"
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include "vault_web.c"
#include "tusb.h"
const char vault_index_start[] = "test";
extern int64_t host_time;
extern int host_commit_fail;
static httpd_req_t r;
/* AddressSanitizer calls this for every free(), including those inside
 * libcjson, while the block is still readable. */
size_t __sanitizer_get_allocated_size(const volatile void *);
static const char *free_marker;static unsigned freed_blocks,freed_with_marker;
void __sanitizer_free_hook(const volatile void *p) {
 if(!free_marker||!p)return;
 size_t n=__sanitizer_get_allocated_size(p),m=strlen(free_marker);freed_blocks++;
 for(size_t i=0;i+m<=n;i++)if(!memcmp((const char*)p+i,free_marker,m)){freed_with_marker++;return;}
}
static void call(const char *uri,int method,const char *body,const char *token,esp_err_t (*fn)(httpd_req_t *)) {
 memset(&r,0,sizeof(r));r.uri=uri;r.method=method;r.body=body;r.content_len=body?strlen(body):0;r.token=token;r.marker="1";r.user_ctx=(void*)fn;guarded_handler(&r);
}
static void expect_cleared(const char *marker,const char *uri,const char *body,const char *token,esp_err_t (*fn)(httpd_req_t *)) {
 free_marker=marker;freed_blocks=freed_with_marker=0;
 call(uri,body?HTTP_POST:HTTP_GET,body,token,fn);
 free_marker=NULL;
 if(!freed_blocks||freed_with_marker){fprintf(stderr,"%s: %u of %u freed blocks still hold request or reply data\n",uri,freed_with_marker,freed_blocks);abort();}
}
int main(void) {
 { char *probe=malloc(16);strcpy(probe,"probe-text");free_marker="probe-text";free(probe);free_marker=NULL;
   assert(freed_blocks==1&&freed_with_marker==1);freed_with_marker=0; } // the free hook works in this build
 assert(vault_runtime_init()==ESP_OK);assert(vault_config_init()==ESP_OK);assert(vault_storage_init()==ESP_OK);
 assert(vault_web_start()==ESP_OK);
 // Setup validation and SD write failures must not report wrong PIN or throttle retries.
 call("/api/unlock",HTTP_POST,"{\"pin\":\"1234\"}",NULL,api_unlock_handler);
 assert(strstr(r.status,"400") && strstr(r.response,"6–63") && vault_runtime_auth_allowed());
 assert(mkdir(VAULT_DIR "/index.tmp",0700)==0);
 call("/api/unlock",HTTP_POST,"{\"pin\":\"123456\"}",NULL,api_unlock_handler);
 assert(strstr(r.status,"500") && strstr(r.response,"setup failed") && vault_runtime_auth_allowed());
 assert(!vault_storage_is_provisioned() && !vault_storage_is_unlocked());
 assert(rmdir(VAULT_DIR "/index.tmp")==0);
 call("/api/unlock",HTTP_POST,"{\"pin\":\"123456\"}",NULL,api_unlock_handler);
 assert(strstr(r.response,"\"success\":true"));char token[65];strcpy(token,s_token);
 call("/api/settings",HTTP_GET,NULL,NULL,api_settings_get);assert(strstr(r.status,"401"));
 call("/api/settings",HTTP_GET,NULL,token,api_settings_get);assert(strstr(r.response,"MyEarPods"));assert(!strstr(r.response,"53cur3ty"));
 call("/api/settings",HTTP_POST,"{\"current_pin\":\"123456\",\"wifi_channel\":257}",token,api_settings_post);assert(strstr(r.status,"400"));
 call("/api/settings",HTTP_POST,"{\"current_pin\":\"123456\",\"wifi_ssid\":\"My vault\",\"auto_lock_sec\":30,\"led_mode\":2}",token,api_settings_post);assert(strstr(r.response,"\"success\":true"));
 vault_config_t cfg;vault_config_get(&cfg);assert(cfg.auto_lock_sec==30&&cfg.led_mode==2&&!strcmp(cfg.wifi_ssid,"My vault"));
 host_commit_fail=1;cfg.auto_lock_sec=60;assert(vault_config_save(&cfg)!=ESP_OK);vault_config_get(&cfg);assert(cfg.auto_lock_sec==30);host_commit_fail=0;
 // HTTP receive mock fragments every read at 13 bytes; stored blocks must still be 4096 bytes.
 char *data=malloc(9002);memset(data,'x',9001);data[9001]=0;
 call("/api/upload?name=notes%22%3Ctest%3E.txt",HTTP_POST,data,token,api_upload_handler);assert(strstr(r.response,"\"success\":true"));
 size_t count=0;assert(vault_storage_list_files(NULL,0,&count)==ESP_OK&&count==1);
 vault_file_record_t rec;vault_storage_list_files(&rec,1,&count);uint64_t total;uint32_t chunk,chunks;
 assert(vault_storage_download_begin(rec.file_id,&total,&chunk,&chunks)==ESP_OK&&total==9001&&chunks==3);
 unsigned char out[4096];size_t n;for(unsigned i=0;i<chunks;i++){assert(vault_storage_download_chunk(rec.file_id,i,out,&n)==ESP_OK);assert(n==(i<2?4096:809));for(size_t j=0;j<n;j++)assert(out[j]=='x');}vault_storage_download_end(rec.file_id);
 call("/api/files",HTTP_GET,NULL,token,api_files_handler);cJSON *files=cJSON_Parse(r.response);assert(files);cJSON_Delete(files);assert(strstr(r.response,"notes\\\"<test>.txt"));
 // Buffers that held request or reply data are cleared before they are freed,
 // also when the JSON is nested, malformed or refused.
 expect_cleared("<test>","/api/files",NULL,token,api_files_handler);assert(strstr(r.response,"<test>"));
 expect_cleared("marker-1","/api/settings","{\"current_pin\":\"123456\",\"wifi_pass\":\"marker-1\"}",token,api_settings_post);assert(strstr(r.response,"\"success\":true"));
 expect_cleared("marker-1","/api/settings","{\"current_pin\":\"123456\",\"wifi_pass\":\"marker-1\",\"led_mode\":9}",token,api_settings_post);assert(strstr(r.status,"400"));
 expect_cleared("marker-1","/api/settings","{\"a\":[{\"b\":\"marker-1\"}],\"current_pin\":\"123456\"}",token,api_settings_post);assert(strstr(r.response,"\"success\":true"));
 expect_cleared("marker-1","/api/settings","{\"marker-1\":1,\"current_pin\":7}",token,api_settings_post);assert(strstr(r.status,"403"));
 expect_cleared("marker-1","/api/change_pin","{\"new_pin\":\"marker-1\"}",token,api_change_pin_handler);assert(strstr(r.status,"403"));
 expect_cleared("marker-1","/api/unlock","{\"note\":\"marker-1\",\"pin\":",NULL,api_unlock_handler);assert(strstr(r.response,"Missing PIN"));
 expect_cleared("marker-1","/api/recovery/unlock","{\"recovery_key\":\"marker-1\",\"new_pin\":\"marker-1\"}",NULL,api_recovery_unlock);assert(strstr(r.status,"409"));
 // A new PIN of the wrong length gets the length message; nothing is counted or changed.
 { char change[160];const char *bad[]={"12345","","0123456789012345678901234567890123456789012345678901234567890123"};
   for(int i=0;i<3;i++){snprintf(change,sizeof(change),"{\"old_pin\":\"123456\",\"new_pin\":\"%s\"}",bad[i]);
    call("/api/change_pin",HTTP_POST,change,token,api_change_pin_handler);
    assert(strstr(r.response,"\"success\":false")&&strstr(r.response,"New credential must contain 6–63 UTF-8 bytes"));
    assert(vault_runtime_auth_allowed()&&vault_storage_verify_pin("123456")==ESP_OK);} }
 // Requests are flat. Deeper JSON is refused before it is parsed; brackets inside text don't count.
 { char deep[400]="{\"pin\":\"123456\",\"a\":";size_t at=strlen(deep);memset(deep+at,'[',100);memset(deep+at+100,']',100);strcpy(deep+at+200,"}");
   cJSON *plain=cJSON_Parse(deep);assert(plain);cJSON_Delete(plain);assert(!parse_json(deep));
   call("/api/unlock",HTTP_POST,deep,NULL,api_unlock_handler);assert(strstr(r.response,"Missing PIN")); }
 { cJSON *ok=parse_json("{\"a\":[[[[[[[1]]]]]]],\"b\":\"[[[[[[[[[[ \\\" {{{{\"}");assert(ok);cJSON_Delete(ok);assert(!parse_json("[[[[[[[[[1]]]]]]]]]")); }
 // Untrusted chunk lengths must fail before allocating/writing the fixed plaintext buffer.
 char hex[33], path[256];hex_encode(rec.file_id,16,hex);snprintf(path,sizeof(path),"%s/%s.bin",VAULT_FILES_DIR,hex);
 FILE *tamper=fopen(path,"r+b");assert(tamper);fseek(tamper,sizeof(vault_container_header_t)+4,SEEK_SET);uint32_t hostile=8192;fwrite(&hostile,1,4,tamper);fclose(tamper);
 assert(vault_storage_download_begin(rec.file_id,&total,&chunk,&chunks)==ESP_OK);assert(vault_storage_download_chunk(rec.file_id,0,out,&n)!=ESP_OK);vault_storage_download_end(rec.file_id);
 tamper=fopen(path,"r+b");assert(tamper);fseek(tamper,sizeof(vault_container_header_t)+4,SEEK_SET);hostile=4096;fwrite(&hostile,1,4,tamper);fclose(tamper);
 // Failed HTTP credentials incur a retry delay without damaging the active session.
 call("/api/unlock",HTTP_POST,"{\"pin\":\"wrong!\"}",NULL,api_unlock_handler);assert(strstr(r.response,"false"));
 call("/api/unlock",HTTP_POST,"{\"pin\":\"123456\"}",NULL,api_unlock_handler);assert(strstr(r.status,"429"));host_time+=40000000;
 // Wrong old credential must not replace or corrupt the active DEK.
 assert(vault_storage_change_pin("bad-pin","abcdef")!=ESP_OK);assert(vault_storage_change_pin("","abcdef")!=ESP_OK);
 assert(vault_storage_download_begin(rec.file_id,&total,&chunk,&chunks)==ESP_OK);assert(vault_storage_download_chunk(rec.file_id,0,out,&n)==ESP_OK);vault_storage_download_end(rec.file_id);
 assert(vault_storage_change_pin("123456","abcdef")==ESP_OK);
 vault_storage_lock();assert(vault_storage_unlock("123456")!=ESP_OK);assert(vault_storage_unlock("abcdef")==ESP_OK);
 // Recovery key: create needs the current PIN and returns the code once.
 vault_storage_lock();call("/api/unlock",HTTP_POST,"{\"pin\":\"abcdef\"}",NULL,api_unlock_handler);assert(strstr(r.response,"\"success\":true"));
 call("/api/recovery",HTTP_GET,NULL,s_token,api_recovery_get);assert(strstr(r.response,"\"present\":false"));
 call("/api/recovery/create",HTTP_POST,"{\"current_pin\":\"wrong!\"}",s_token,api_recovery_create);assert(strstr(r.status,"403"));
 host_time+=40000000;call("/api/unlock",HTTP_POST,"{\"pin\":\"abcdef\"}",NULL,api_unlock_handler);assert(strstr(r.response,"\"success\":true")); // idle auto-lock ran
 call("/api/recovery/create",HTTP_POST,"{\"current_pin\":\"abcdef\"}",s_token,api_recovery_create);assert(strstr(r.response,"\"success\":true"));
 char rk[VAULT_RECOVERY_CODE_BUF],rk_id[VAULT_RECOVERY_ID_BUF];const char *rp=strstr(r.response,"\"recovery_key\":\"");assert(rp);memcpy(rk,rp+16,35);rk[35]=0;
 rp=strstr(r.response,"\"key_id\":\"");assert(rp);memcpy(rk_id,rp+10,9);rk_id[9]=0;
 call("/api/recovery",HTTP_GET,NULL,s_token,api_recovery_get);assert(strstr(r.response,"\"present\":true")&&strstr(r.response,rk_id));
 { vault_meta_header_t before,after;FILE *mf=fopen(VAULT_META_PATH,"rb");assert(fread(&before,1,sizeof(before),mf)==sizeof(before));fclose(mf);
   char again[VAULT_RECOVERY_CODE_BUF],again_id[VAULT_RECOVERY_ID_BUF];assert(vault_storage_recovery_create(again,again_id)==ESP_OK);
   mf=fopen(VAULT_META_PATH,"rb");assert(fread(&after,1,sizeof(after),mf)==sizeof(after));fclose(mf);assert(!memcmp(&before,&after,sizeof(before))); // vault.meta untouched
   assert(vault_recovery_unwrap(rk,(uint8_t*)out)==ESP_ERR_INVALID_STATE);strcpy(rk,again);strcpy(rk_id,again_id); } // replacing revokes the old code
 // Lost PIN: typos and malformed keys are not counted; a wrong key is.
 vault_storage_lock();
 char body[256],typo[VAULT_RECOVERY_CODE_BUF];strcpy(typo,rk);typo[0]=typo[0]=='0'?'1':'0';
 snprintf(body,sizeof(body),"{\"recovery_key\":\"%s\",\"new_pin\":\"zyxwvu\"}",typo);call("/api/recovery/unlock",HTTP_POST,body,NULL,api_recovery_unlock);
 assert(strstr(r.status,"400")&&strstr(r.response,"typo")&&vault_runtime_auth_allowed()&&!vault_storage_is_unlocked());
 call("/api/recovery/unlock",HTTP_POST,"{\"recovery_key\":\"ABCDE\",\"new_pin\":\"zyxwvu\"}",NULL,api_recovery_unlock);assert(strstr(r.status,"400")&&vault_runtime_auth_allowed());
 snprintf(body,sizeof(body),"{\"recovery_key\":\"%s\",\"new_pin\":\"short\"}",rk);call("/api/recovery/unlock",HTTP_POST,body,NULL,api_recovery_unlock);assert(strstr(r.status,"400")&&!vault_storage_is_unlocked());
 uint8_t other[16]={1,2,3};char wrong[VAULT_RECOVERY_CODE_BUF];assert(vault_recovery_encode(other,wrong)==ESP_OK);
 snprintf(body,sizeof(body),"{\"recovery_key\":\"%s\",\"new_pin\":\"zyxwvu\"}",wrong);call("/api/recovery/unlock",HTTP_POST,body,NULL,api_recovery_unlock);
 assert(strstr(r.status,"403")&&!vault_runtime_auth_allowed()&&!vault_storage_is_unlocked()&&vault_storage_unlock("abcdef")==ESP_OK);vault_storage_lock();
 snprintf(body,sizeof(body),"{\"recovery_key\":\"%s\",\"new_pin\":\"zyxwvu\"}",rk);call("/api/recovery/unlock",HTTP_POST,body,NULL,api_recovery_unlock);assert(strstr(r.status,"429"));host_time+=40000000;
 // The right key (typed loosely) unlocks, starts a session and replaces the PIN; data stays readable.
 for(char *q=body+17;*q&&*q!='"';q++) if(*q>='A'&&*q<='Z')*q=(char)(*q-'A'+'a'); else if(*q=='-')*q=' ';
 call("/api/recovery/unlock",HTTP_POST,body,NULL,api_recovery_unlock);assert(strstr(r.response,"\"success\":true")&&vault_storage_is_unlocked()&&vault_runtime_auth_allowed());
 assert(vault_storage_download_begin(rec.file_id,&total,&chunk,&chunks)==ESP_OK);assert(vault_storage_download_chunk(rec.file_id,0,out,&n)==ESP_OK&&out[0]=='x');vault_storage_download_end(rec.file_id);
 call("/api/recovery/unlock",HTTP_POST,body,NULL,api_recovery_unlock);assert(strstr(r.status,"409"));
 vault_storage_lock();assert(vault_storage_unlock("abcdef")!=ESP_OK);assert(vault_storage_unlock("zyxwvu")==ESP_OK);
 // Changing the PIN keeps the recovery key valid.
 assert(vault_storage_change_pin("zyxwvu","abcdef")==ESP_OK);vault_storage_lock();
 assert(vault_storage_unlock_with_recovery(rk,"abcdef")==ESP_OK);vault_storage_lock();assert(vault_storage_unlock("abcdef")==ESP_OK);
 // Remove needs the PIN; afterwards only the PIN works.
 call("/api/recovery/remove",HTTP_POST,"{\"current_pin\":\"abcdef\"}",s_token,api_recovery_remove);assert(strstr(r.response,"\"success\":true"));
 call("/api/recovery",HTTP_GET,NULL,s_token,api_recovery_get);assert(strstr(r.response,"\"present\":false"));
 vault_storage_lock();snprintf(body,sizeof(body),"{\"recovery_key\":\"%s\",\"new_pin\":\"zyxwvu\"}",rk);call("/api/recovery/unlock",HTTP_POST,body,NULL,api_recovery_unlock);
 assert(strstr(r.status,"404")&&vault_runtime_auth_allowed());assert(vault_storage_unlock("abcdef")==ESP_OK);
 // Incomplete upload cannot commit; empty upload must include an authenticated empty chunk.
 unsigned char id[16];assert(vault_storage_upload_begin("short.bin",4097,id)==ESP_OK);assert(vault_storage_upload_chunk(id,0,(uint8_t*)data,13)!=ESP_OK);assert(vault_storage_upload_commit(id)!=ESP_OK);vault_storage_upload_abort(id);
 assert(vault_storage_upload_begin("empty.bin",0,id)==ESP_OK);assert(vault_storage_upload_chunk(id,0,NULL,0)==ESP_OK);assert(vault_storage_upload_commit(id)==ESP_OK);
 // Authentication protects the zero-record index too, and unlock fails closed on corruption.
 assert(vault_storage_delete_file(rec.file_id)==ESP_OK);assert(vault_storage_delete_file(id)==ESP_OK);
 vault_storage_lock();FILE *fp=fopen(VAULT_INDEX_PATH,"r+b");assert(fp);assert(fseek(fp,-1,SEEK_END)==0);int c=fgetc(fp);fseek(fp,-1,SEEK_END);fputc(c^1,fp);fclose(fp);assert(vault_storage_unlock("abcdef")!=ESP_OK);assert(!vault_storage_is_unlocked());
 // Restore an empty authenticated index for idle timeout testing via a fresh test vault.
 remove(VAULT_META_PATH);remove(VAULT_INDEX_PATH);assert(vault_storage_create("abcdef")==ESP_OK);
 vault_runtime_touch();host_time+=31000000;vault_runtime_poll();assert(!vault_storage_is_unlocked());
 // Browser session expires on locking; the server does not trust stale tokens.
 call("/api/settings",HTTP_GET,NULL,token,api_settings_get);assert(strstr(r.status,"401"));
 // Host and Origin checks reject rebinding and foreign browser origins.
 call("/api/status",HTTP_GET,NULL,NULL,api_status_handler);
 assert(!strstr(r.response,"64000"));
 r.host="attacker.example";r.response[0]=0;r.status[0]=0;guarded_handler(&r);assert(strstr(r.status,"403"));
 r.host="192.168.4.1";r.origin="https://attacker.example";r.response[0]=0;r.status[0]=0;guarded_handler(&r);assert(strstr(r.status,"403"));
 r.origin="https://aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.example";r.response[0]=0;r.status[0]=0;guarded_handler(&r);assert(strstr(r.status,"403"));
 // A valid tag followed by unauthenticated trailing bytes is rejected.
 vault_storage_lock();assert(vault_storage_unlock("abcdef")==ESP_OK);
 FILE *extra=fopen(VAULT_INDEX_PATH,"ab");assert(extra);fputc(0,extra);fclose(extra);
 vault_storage_lock();assert(vault_storage_unlock("abcdef")!=ESP_OK);assert(!vault_storage_is_unlocked());
 // Exported drive owns storage: browser locking/mutations must wait for eject.
 remove(VAULT_META_PATH);remove(VAULT_INDEX_PATH);assert(vault_storage_create("123456")==ESP_OK);
 call("/api/unlock",HTTP_POST,"{\"pin\":\"123456\"}",NULL,api_unlock_handler);strcpy(token,s_token);
 assert(vault_storage_drive_open(true)==ESP_OK && vault_drive_create_step()==ESP_OK);
 call("/api/lock",HTTP_POST,"{}",token,api_lock_handler);assert(strstr(r.status,"409") && vault_storage_is_unlocked());
 call("/api/upload?name=test.bin",HTTP_POST,"test",token,api_upload_handler);assert(strstr(r.status,"409"));
 call("/api/status",HTTP_GET,NULL,token,api_status_handler);assert(strstr(r.response,"\"usb_drive_ready\":true"));
 assert(tud_msc_start_stop_cb(0,0,false,true));
 // Write block: per-connection choice, saved default, and no switching while exported.
 call("/api/usb/connect",HTTP_POST,"{\"read_only\":1}",token,api_usb_connect);assert(strstr(r.status,"400") && !vault_msc_exported());
 call("/api/usb/connect",HTTP_POST,"[]",token,api_usb_connect);assert(strstr(r.status,"400") && !vault_msc_exported());
 call("/api/settings",HTTP_POST,"{\"current_pin\":\"123456\",\"usb_read_only\":true}",token,api_settings_post);assert(strstr(r.response,"\"success\":true"));
 call("/api/settings",HTTP_GET,NULL,token,api_settings_get);assert(strstr(r.response,"\"usb_read_only\":true"));
 call("/api/usb/connect",HTTP_POST,NULL,token,api_usb_connect);assert(strstr(r.response,"\"read_only\":true"));
 call("/api/status",HTTP_GET,NULL,token,api_status_handler);assert(strstr(r.response,"\"usb_drive_read_only\":true"));
 assert(!tud_msc_is_writable_cb(0));
 call("/api/usb/connect",HTTP_POST,"{\"read_only\":false}",token,api_usb_connect);assert(strstr(r.status,"409") && strstr(r.response,"switching"));
 call("/api/usb/connect",HTTP_POST,"{\"read_only\":true}",token,api_usb_connect);assert(strstr(r.response,"\"success\":true"));
 assert(tud_msc_start_stop_cb(0,0,false,true));
 call("/api/usb/connect",HTTP_POST,"{\"read_only\":false}",token,api_usb_connect);assert(strstr(r.response,"\"read_only\":false"));
 call("/api/status",HTTP_GET,NULL,token,api_status_handler);assert(strstr(r.response,"\"usb_drive_read_only\":false"));
 assert(tud_msc_is_writable_cb(0));
 assert(tud_msc_start_stop_cb(0,0,false,true));
 // The old shared factory Wi-Fi password is refused; Bluetooth and screen switches persist.
 call("/api/settings",HTTP_POST,"{\"current_pin\":\"123456\",\"wifi_pass\":\"53cur3ty\"}",token,api_settings_post);
 assert(strstr(r.status,"400")&&strstr(r.response,"factory"));
 call("/api/settings",HTTP_GET,NULL,token,api_settings_get);assert(strstr(r.response,"\"ble_enabled\":false")&&strstr(r.response,"\"lcd_hide_wifi\":false"));
 call("/api/settings",HTTP_POST,"{\"current_pin\":\"123456\",\"ble_enabled\":true,\"lcd_hide_wifi\":true}",token,api_settings_post);assert(strstr(r.response,"\"success\":true"));
 call("/api/settings",HTTP_GET,NULL,token,api_settings_get);assert(strstr(r.response,"\"ble_enabled\":true")&&strstr(r.response,"\"lcd_hide_wifi\":true"));
 call("/api/settings",HTTP_POST,"{\"current_pin\":\"123456\",\"ble_enabled\":1}",token,api_settings_post);assert(strstr(r.status,"400"));
 call("/api/lock",HTTP_POST,"{}",token,api_lock_handler);assert(!vault_storage_is_unlocked());
 // Failed attempts survive a restart (NVS), and the delay grows past 32 s.
 extern uint16_t host_u16;
 for(int i=1;i<=7;i++){host_time+=1000000000LL;call("/api/unlock",HTTP_POST,"{\"pin\":\"999999\"}",NULL,api_unlock_handler);
  assert(strstr(r.response,"Incorrect PIN")&&host_u16==i);}
 host_time+=60000000;assert(!vault_runtime_auth_allowed()); /* 7 failures: 2 minutes */
 assert(vault_runtime_init()==ESP_OK); /* power cycle */
 assert(!vault_runtime_auth_allowed());
 call("/api/unlock",HTTP_POST,"{\"pin\":\"123456\"}",NULL,api_unlock_handler);assert(strstr(r.status,"429")&&strstr(r.response,"2 minutes"));
 host_time+=119000000;call("/api/unlock",HTTP_POST,"{\"pin\":\"123456\"}",NULL,api_unlock_handler);assert(strstr(r.response,"seconds"));
 host_time+=2000000;call("/api/unlock",HTTP_POST,"{\"pin\":\"123456\"}",NULL,api_unlock_handler);
 assert(strstr(r.response,"\"success\":true")&&host_u16==0);
 assert(vault_runtime_init()==ESP_OK&&vault_runtime_auth_allowed());
 vault_storage_lock();
 // Reset after a durable reservation but before checking the credential.
 assert(vault_runtime_auth_begin() && host_u16==1);
 assert(vault_runtime_init()==ESP_OK && !vault_runtime_auth_allowed());
 host_time+=3000000;
 assert(vault_runtime_auth_begin() && host_u16==2);
 assert(vault_runtime_auth_result(true) && host_u16==0);
 // Failure writing success state denies success and retains the last written count.
 assert(vault_runtime_auth_begin() && host_u16==1);
 host_commit_fail=1;
 assert(!vault_runtime_auth_result(true) && vault_runtime_auth_fault());
 host_commit_fail=0;
 assert(vault_runtime_init()==ESP_OK && !vault_runtime_auth_allowed());
 host_time+=3000000;
 assert(vault_runtime_auth_begin() && vault_runtime_auth_result(true));
 // Unexpected open/read errors cannot be mistaken for an absent counter.
 extern int host_retry_open_error, host_retry_read_error, host_nvs_commit_error;
 host_retry_open_error=ESP_FAIL;
 assert(vault_runtime_init()==ESP_FAIL && vault_runtime_auth_fault());
 host_retry_open_error=0;host_retry_read_error=ESP_ERR_NVS_TYPE_MISMATCH;
 assert(vault_runtime_init()==ESP_ERR_NVS_TYPE_MISMATCH && !vault_runtime_auth_allowed());
 host_retry_read_error=0;
 assert(vault_runtime_init()==ESP_OK && vault_runtime_auth_allowed());
 // IDF writes during nvs_set; inject a later commit API error independently.
 host_nvs_commit_error=ESP_ERR_NVS_INVALID_HANDLE;
 assert(!vault_runtime_auth_begin() && host_u16==1 && vault_runtime_auth_fault());
 host_nvs_commit_error=0;
 assert(vault_runtime_init()==ESP_OK && !vault_runtime_auth_allowed());
 host_time+=3000000;
 assert(vault_runtime_auth_begin() && vault_runtime_auth_result(true));
 // A failed reservation write latches authentication closed before verification.
 extern unsigned host_kdf_calls;
 unsigned calls_before=host_kdf_calls;
 host_commit_fail=1;
 call("/api/unlock",HTTP_POST,"{\"pin\":\"123456\"}",NULL,api_unlock_handler);
 assert(strstr(r.status,"503") && vault_runtime_auth_fault()&&!vault_runtime_auth_allowed()&&!vault_storage_is_unlocked());
 assert(host_kdf_calls==calls_before);
 host_time+=1000000000LL;
 call("/api/unlock",HTTP_POST,"{\"pin\":\"123456\"}",NULL,api_unlock_handler);
 assert(strstr(r.response,"service required")&&!vault_storage_is_unlocked());
 host_commit_fail=0;
 // An initialized record may not silently regenerate a missing counter.
 extern uint16_t host_schema;
 extern int host_u16_set, host_schema_set, host_schema_write_error;
 assert(host_schema_set && host_schema==1);
 host_u16_set=0;
 assert(vault_runtime_init()==ESP_ERR_INVALID_STATE && vault_runtime_auth_fault());
 assert(!host_u16_set && !vault_runtime_auth_allowed());
 // Unknown schema may not be silently overwritten.
 host_u16_set=1;host_u16=5;host_schema=2;
 assert(vault_runtime_init()==ESP_ERR_INVALID_STATE && host_schema==2 && host_u16==5);
 // Legacy count without marker is migrated without clearing failures.
 host_schema_set=0;host_schema_write_error=ESP_FAIL;
 assert(vault_runtime_init()==ESP_FAIL && host_u16==5 && !host_schema_set);
 host_schema_write_error=0;
 assert(vault_runtime_init()==ESP_OK && host_schema_set && host_schema==1 && host_u16==5);
 assert(!vault_runtime_auth_allowed());
 host_time+=33000000;
 assert(vault_runtime_auth_begin() && host_u16==6 && vault_runtime_auth_result(true));
 // Fully absent state is still accepted for development compatibility.
 host_schema_set=0;host_u16_set=0;host_schema_write_error=ESP_FAIL;
 assert(vault_runtime_init()==ESP_FAIL && host_u16_set && host_u16==0 && !host_schema_set);
 host_schema_write_error=0;
 assert(vault_runtime_init()==ESP_OK && host_schema_set && vault_runtime_auth_allowed());
 puts("Versioned retry record checks passed (partial loss, unknown version, legacy migration, interrupted initialization)");
 puts("Retry fault checks passed (pre-attempt reset, set failure, open/read failure, commit API error, no KDF on refused attempt)");
 free(data);puts("Host firmware regression checks passed (fragmented HTTP, sessions, settings, storage, credentials, recovery key, idle lock, USB ownership)");return 0;
}

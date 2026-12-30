#include "board.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include "esp_event.h"
#include "esp_wifi.h"
#include "esp_http_client.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "cJSON.h"

typedef struct {char ssid[33],pass[65],base[120],token[49];} config_t;
typedef struct {uint32_t op; uint8_t rounds; bool mute;} mark_t;
typedef struct {int rev,n; char feed[48]; item_t rows[MAX_ITEMS]; mark_t marks[MAX_ITEMS];} cache_t;
static config_t cfg;
static cache_t cur,next;
static nvs_handle_t store;
static SemaphoreHandle_t lock;
static TaskHandle_t worker;
static volatile bool connected;
static const char *info="正在连接";
static char response[32769];
static int used;
static bool overflow;
static int64_t ms(void){return esp_timer_get_time()/1000;}
static bool valid(void){return time(NULL)>1735689600;}
static void take(void){xSemaphoreTake(lock,portMAX_DELAY);}
static void give(void){xSemaphoreGive(lock);}
static bool save(const cache_t *s){
 return nvs_set_blob(store,"cache",s,sizeof *s)==ESP_OK&&nvs_commit(store)==ESP_OK;
}
static const char *str(cJSON *o,const char *key){
 return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o,key));
}
static int num(cJSON *o,const char *key){
 cJSON *p=cJSON_GetObjectItemCaseSensitive(o,key);
 return cJSON_IsNumber(p)&&p->valueint==p->valuedouble?p->valueint:0;
}
static bool copy(char *dst,size_t n,const char *src){
 if(!src||strlen(src)>=n)return false;
 strcpy(dst,src);
 return true;
}
#define FIELD(o,k) copy((o)->k,sizeof (o)->k,str(j,#k))
static void provision(void){
 view_t v={.info="USB 配置"};
 screen_draw(&v);
 ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0,2048,0,0,NULL,0));
 char buf[1024];
 int i=0;
 for(;;){
  uint8_t ch;
  if(uart_read_bytes(UART_NUM_0,&ch,1,pdMS_TO_TICKS(500))!=1){
   puts("BB_READY");fflush(stdout);continue;
  }
  if(ch=='\r')continue;
  if(ch!='\n'){if(i<sizeof buf-1)buf[i++]=ch;continue;}
  buf[i]=0;i=0;
  cJSON *j=cJSON_Parse(buf);
  config_t conf={0};
  bool ok=j&&FIELD(&conf,ssid)&&FIELD(&conf,pass)&&FIELD(&conf,base)&&FIELD(&conf,token)
    &&conf.ssid[0]&&!strncmp(conf.base,"http://",7)&&strlen(conf.token)==48
    &&strspn(conf.token,"0123456789abcdef")==48;
  cJSON_Delete(j);
  if(!ok){puts("BB_INVALID");continue;}
  esp_err_t e=nvs_erase_key(store,"cache");
  if(e!=ESP_OK&&e!=ESP_ERR_NVS_NOT_FOUND)ESP_ERROR_CHECK(e);
  ESP_ERROR_CHECK(nvs_set_blob(store,"cfg",&conf,sizeof conf));
  ESP_ERROR_CHECK(nvs_commit(store));
  puts("BB_SAVED");fflush(stdout);vTaskDelay(pdMS_TO_TICKS(500));esp_restart();
 }
}
static time_t utc(const char *s){
 struct tm t={0};
 if(!s||strlen(s)!=20||!strptime(s,"%Y-%m-%dT%H:%M:%SZ",&t))return 0;
 time_t ts=mktime(&t)+28800;
 char check[24];
 gmtime_r(&ts,&t);
 strftime(check,sizeof check,"%Y-%m-%dT%H:%M:%SZ",&t);
 return strcmp(s,check)?0:ts;
}
static bool decode(cJSON *root){
 memset(&next,0,sizeof next);
 cJSON *list=cJSON_GetObjectItemCaseSensitive(root,"items");
 next.rev=num(root,"revision");
 if(num(root,"schema")!=1||next.rev<=0||!copy(next.feed,sizeof next.feed,str(root,"feed_id"))||
    !next.feed[0]||!cJSON_IsArray(list)||cJSON_GetArraySize(list)>MAX_ITEMS)return false;
 cJSON *j;
 cJSON_ArrayForEach(j,list){
  item_t *x=&next.rows[next.n];
  const char *status=str(j,"status");
  if(!status)return false;
  if(!strcmp(status,"done")||!strcmp(status,"cancelled"))continue;
  if(strcmp(status,"open")||!FIELD(x,id)||strlen(x->id)!=16||strspn(x->id,"0123456789abcdef")!=16||
    !FIELD(x,title)||!FIELD(x,body))return false;
  for(int i=0;i<next.n;i++)if(!strcmp(x->id,next.rows[i].id))return false;
  x->due=utc(str(j,"due_at"));x->end=utc(str(j,"expires_at"));
  x->version=num(j,"version");x->priority=num(j,"priority");
  if(x->due<=0||x->end<=x->due||x->version<=0||x->priority<1||x->priority>2)return false;
  next.n++;
 }
 return true;
}
static void wifi_event(void *p,esp_event_base_t base,int32_t id,void *data){
 if(base==IP_EVENT){connected=true;if(worker)xTaskNotifyGive(worker);}
 else if(id==WIFI_EVENT_STA_DISCONNECTED)connected=false;
}
static esp_err_t receive(esp_http_client_event_t *ev){
 if(ev->event_id==HTTP_EVENT_ON_DATA){
  if(ev->data_len>32768-used){overflow=true;return ESP_FAIL;}
  memcpy(response+used,ev->data,ev->data_len);used+=ev->data_len;
 }
 // Node sends an HTTP Date header, also available on an isolated LAN.
 if(ev->event_id==HTTP_EVENT_ON_HEADER&&!strcasecmp(ev->header_key,"Date")&&
    esp_http_client_get_status_code(ev->client)==200){
  struct tm t={0};
  if(strptime(ev->header_value,"%a, %d %b %Y %H:%M:%S GMT",&t)){
   time_t ts=mktime(&t)+28800;
   if(ts>1735689600&&llabs(ts-time(NULL))>2){
    struct timeval tv={.tv_sec=ts};settimeofday(&tv,NULL);
   }
  }
 }
 return ESP_OK;
}
static int request(const char *post){
 char url[160],auth[64];
 snprintf(url,sizeof url,"%s/v1/%s",cfg.base,post?"complete":"feed");
 snprintf(auth,sizeof auth,"Bearer %s",cfg.token);
 esp_http_client_config_t conf={.url=url,.event_handler=receive,.timeout_ms=5000,.disable_auto_redirect=true};
 esp_http_client_handle_t h=esp_http_client_init(&conf);
 if(!h)return -1;
 used=0;overflow=false;
 esp_http_client_set_header(h,"Authorization",auth);
 if(post){
  esp_http_client_set_method(h,HTTP_METHOD_POST);
  esp_http_client_set_header(h,"Content-Type","application/json");
  esp_http_client_set_post_field(h,post,strlen(post));
 }
 int code=-1;
 if(esp_http_client_perform(h)==ESP_OK&&!overflow)code=esp_http_client_get_status_code(h);
 response[used]=0;
 esp_http_client_cleanup(h);
 return code;
}
static bool pull(void){
 int code=request(NULL);
 cJSON *j=code==200?cJSON_ParseWithOpts(response,NULL,true):NULL;
 bool ok=j&&decode(j);
 cJSON_Delete(j);
 take();
 if(!ok)info=code==401||code==403?"检查密钥":code==200?"数据异常":"同步失败";
 else if(cur.rev&&(strcmp(cur.feed,next.feed)||next.rev<cur.rev)){info="请重新配置";ok=false;}
 else{
  for(int i=0;i<next.n;i++)for(int k=0;k<cur.n;k++)
   if(!strcmp(next.rows[i].id,cur.rows[k].id)&&next.rows[i].version==cur.rows[k].version)
    next.marks[i]=cur.marks[k];
  if(memcmp(&next,&cur,sizeof cur)&&!save(&next)){info="保存失败";ok=false;}
  else{cur=next;info="已同步";}
 }
 give();
 return ok;
}
static void sync_task(void *p){
 int backoff=5;
 for(;;){
  int delay=15;
  if(!connected){
   esp_wifi_connect();delay=5;
  }else if(pull()){
   backoff=5;
   for(int i=0;i<cur.n;i++){
    char msg[240];
    take();
    uint32_t op=cur.marks[i].op;
    item_t *x=&cur.rows[i];
    snprintf(msg,sizeof msg,"{\"feed_id\":\"%s\",\"id\":\"%s\",\"expected_version\":%d,\"op_id\":\"%s-%d-%08lx\"}",
      cur.feed,x->id,x->version,x->id,x->version,(unsigned long)op);
    give();
    if(!op)continue;
    int status=request(msg);
    if(status==200||status==409||status==410){delay=1;pull();break;}
    take();info="回执待重试";give();break;
   }
  }else{delay=backoff;backoff=backoff<30?backoff*2:60;}
  ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(delay*1000));
 }
}
static bool earlier(const item_t *a,const item_t *b,time_t now){
 bool ad=a->due<=now,bd=b->due<=now;
 if(ad!=bd)return ad;
 if(ad&&a->priority!=b->priority)return a->priority>b->priority;
 if(a->due!=b->due)return a->due<b->due;
 return strcmp(a->id,b->id)<0;
}
static int order[MAX_ITEMS];
static int sorted(time_t now){
 int n=0;
 for(int i=0;i<cur.n;i++){
  if(cur.rows[i].end<=now)continue;
  int j=n++;
  while(j>0&&earlier(&cur.rows[i],&cur.rows[order[j-1]],now)){
   order[j]=order[j-1];j--;
  }
  order[j]=i;
 }
 return n;
}
static int button(int idx,int pin){
 static int64_t start[3];
 static bool fired[3];
 int64_t now=ms();
 if(!gpio_get_level(pin)){
  if(!start[idx])start[idx]=now;
  if(!fired[idx]&&now-start[idx]>=(idx==2?1500:25)){
   fired[idx]=true;return idx==2?2:1;
  }
 }else{
  bool tap=start[idx]&&now-start[idx]>=25&&!fired[idx];
  start[idx]=0;fired[idx]=false;
  if(idx==2&&tap)return 1;
 }
 return 0;
}
static void operate(const view_t *v,int action){
 for(int k=0;k<cur.n;k++){
  item_t *x=&cur.rows[k];
  if(strcmp(x->id,v->item.id)||x->version!=v->item.version||x->end<=time(NULL))continue;
  mark_t prev=cur.marks[k];
  cur.marks[k].mute=true;
  if(action==2&&!prev.op)cur.marks[k].op=esp_random()|1;
  if(!save(&cur)){cur.marks[k]=prev;info="保存失败";}
  else if(action==2)xTaskNotifyGive(worker);
  return;
 }
}
static void ui(void){
 view_t v={0},last={0};
 char pressed_id[17]={0};
 int pressed_version=0;
 int pages=1,page=0,idx=0;
 int64_t sound=-1000,next_round=0;
 time_t minute=-1;
 for(;;){
  if(!gpio_get_level(PIN_OK)&&!pressed_id[0]&&last.count){
   strcpy(pressed_id,last.item.id);pressed_version=last.item.version;
  }
  int prev=button(0,PIN_PREV),down=button(1,PIN_NEXT),ok=button(2,PIN_OK);
  if(strcmp(pressed_id,last.item.id)||pressed_version!=last.item.version)ok=0;
  if(gpio_get_level(PIN_OK))pressed_id[0]=0;
  time_t now=time(NULL);
  bool clock_ok=valid();
  take();
  if(ok&&last.count){operate(&last,ok);sound=-1000;}
  int n=sorted(now);
  if(idx>=n){idx=0;page=0;}
  if(n&&last.count&&strcmp(last.item.id,cur.rows[order[idx]].id)){idx=0;page=0;}
  if(n&&prev){if(page)page--;else{idx=(idx+n-1)%n;page=0;}}
  if(n&&down){if(page+1<pages)page++;else{idx=(idx+1)%n;page=0;}}
  bool active=false,ring=false;
  for(int i=0;i<n&&clock_ok;i++){
   int k=order[i];
   mark_t *m=&cur.marks[k];
   const item_t *x=&cur.rows[k];
   if(m->mute||now<x->due)continue;
   active=true;
   if(!m->rounds||(x->priority==2&&m->rounds<3&&ms()>=next_round)){
    if(!ring){idx=i;page=0;}
    m->rounds++;ring=true;
   }
  }
  if(ring){sound=ms();next_round=sound+30000;if(!save(&cur))info="保存失败";}
  if(!active)sound=-1000;
  v=(view_t){.count=n,.index=idx,.page=page,.online=connected,.valid=clock_ok};
  strlcpy(v.info,connected?info:"离线缓存",sizeof v.info);
  if(n){
   int k=order[idx];
   v.item=cur.rows[k];v.muted=cur.marks[k].mute;v.pending=cur.marks[k].op!=0;
   if(last.item.version!=v.item.version)page=v.page=0;
  }
  give();
  int64_t dt=ms()-sound;
  gpio_set_level(PIN_BUZZ,dt<130||(dt>=230&&dt<360));
  if(memcmp(&last,&v,sizeof v)||minute!=now/60){
   pages=screen_draw(&v);last=v;minute=now/60;
  }
  vTaskDelay(pdMS_TO_TICKS(20));
 }
}
void app_main(void){
 setenv("TZ","CST-8",1);tzset();
 ESP_ERROR_CHECK(nvs_flash_init());
 ESP_ERROR_CHECK(nvs_open("pager",NVS_READWRITE,&store));
 lock=xSemaphoreCreateMutex();
 gpio_config_t pins={.pin_bit_mask=(1ULL<<PIN_PREV)|(1ULL<<PIN_NEXT)|(1ULL<<PIN_OK),
  .mode=GPIO_MODE_INPUT,.pull_up_en=GPIO_PULLUP_ENABLE};
 ESP_ERROR_CHECK(gpio_config(&pins));
 ESP_ERROR_CHECK(gpio_set_direction(PIN_BUZZ,GPIO_MODE_OUTPUT));
 gpio_set_level(PIN_BUZZ,0);
 screen_init();
 size_t size=sizeof cfg;
 if(nvs_get_blob(store,"cfg",&cfg,&size)!=ESP_OK||size!=sizeof cfg||
    (!gpio_get_level(PIN_PREV)&&!gpio_get_level(PIN_NEXT)))provision();
 size=sizeof cur;
 if(nvs_get_blob(store,"cache",&cur,&size)!=ESP_OK||size!=sizeof cur||cur.n<0||cur.n>MAX_ITEMS)
  memset(&cur,0,sizeof cur);
 ESP_ERROR_CHECK(esp_netif_init());
 ESP_ERROR_CHECK(esp_event_loop_create_default());
 esp_netif_create_default_wifi_sta();
 wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();
 ESP_ERROR_CHECK(esp_wifi_init(&init));
 ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
 ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,wifi_event,NULL));
 ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,wifi_event,NULL));
 ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
 wifi_config_t wifi={0};
 memcpy(wifi.sta.ssid,cfg.ssid,strlen(cfg.ssid));
 memcpy(wifi.sta.password,cfg.pass,strlen(cfg.pass));
 ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA,&wifi));
 ESP_ERROR_CHECK(esp_wifi_start());
 esp_sntp_config_t ntp=ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
 ESP_ERROR_CHECK(esp_netif_sntp_init(&ntp));
 if(xTaskCreate(sync_task,"sync",10240,NULL,4,&worker)!=pdPASS)abort();
 ui();
}

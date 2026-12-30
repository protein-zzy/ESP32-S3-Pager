#include "board.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_lcd_io_spi.h"
#include "esp_attr.h"

#define W 320
#define STRIP 16
#define WHITE 0xffff
#define JADE 0x4f57
#define PALE 0xaf1f
#define GOLD 0xfd69
#define RED 0xfb8c
static esp_lcd_panel_handle_t lcd;
static SemaphoreHandle_t sent;
static DMA_ATTR uint16_t pixels[W*STRIP];
extern const uint8_t font[] asm("_binary_glyphs_bin_start");
extern const uint8_t font_end[] asm("_binary_glyphs_bin_end");
static bool finish(esp_lcd_panel_io_handle_t io,esp_lcd_panel_io_event_data_t *ev,void *arg){
 BaseType_t wake=pdFALSE;
 xSemaphoreGiveFromISR(sent,&wake);
 return wake==pdTRUE;
}
void screen_init(void){
 if((uintptr_t)font_end-(uintptr_t)font!=695296)abort();
 sent=xSemaphoreCreateBinary();
 spi_bus_config_t bus={.mosi_io_num=PIN_MOSI,.miso_io_num=-1,.sclk_io_num=PIN_CLK,
   .quadwp_io_num=-1,.quadhd_io_num=-1,.max_transfer_sz=sizeof pixels};
 ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST,&bus,SPI_DMA_CH_AUTO));
 esp_lcd_panel_io_handle_t io;
 esp_lcd_panel_io_spi_config_t cfg={.dc_gpio_num=PIN_DC,.cs_gpio_num=PIN_CS,.pclk_hz=LCD_MHZ*1000000,
  .lcd_cmd_bits=8,.lcd_param_bits=8,.spi_mode=0,.trans_queue_depth=2,.on_color_trans_done=finish};
 ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST,&cfg,&io));
 esp_lcd_panel_dev_config_t panel={.reset_gpio_num=PIN_RST,.bits_per_pixel=16,
  .rgb_ele_order=LCD_BGR?LCD_RGB_ELEMENT_ORDER_BGR:LCD_RGB_ELEMENT_ORDER_RGB};
 ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io,&panel,&lcd));
 ESP_ERROR_CHECK(esp_lcd_panel_reset(lcd));
 ESP_ERROR_CHECK(esp_lcd_panel_init(lcd));
 ESP_ERROR_CHECK(esp_lcd_panel_invert_color(lcd,LCD_INVERT));
 ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(lcd,true));
 ESP_ERROR_CHECK(esp_lcd_panel_mirror(lcd,LCD_MIRROR_X,LCD_MIRROR_Y));
 ESP_ERROR_CHECK(esp_lcd_panel_set_gap(lcd,LCD_X,LCD_Y));
 ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(lcd,true));
}
static unsigned codepoint(const char **str){
 const unsigned char *p=(const unsigned char*)*str;
 unsigned c=*p++;
 if(c>=128){
  int n=c<192?0:c<224?1:c<240?2:3;
  c=n?c&((1u<<(6-n))-1):'?';
  while(n--){
   if((*p&192)!=128){c='?';break;}
   c=(c<<6)|(*p++&63);
  }
 }
 *str=(const char*)p;
 return c;
}
static int glyph(unsigned c){
 static const unsigned ranges[][2]={{0,128},{0x2000,0x2070},{0x3000,0x3100},{0x4e00,0xa000},{0xff00,0xfff0}};
 unsigned offset=0;
 for(int i=0;i<5;i++){
  if(c>=ranges[i][0]&&c<ranges[i][1])return offset+c-ranges[i][0];
  offset+=ranges[i][1]-ranges[i][0];
 }
 return '?';
}
typedef struct {uint16_t x,y,id,color;} letter;
static letter letters[500];
static int used;
static void put(unsigned c,int x,int y,uint16_t color){
 if(used<500)letters[used++]=(letter){x,y,glyph(c),__builtin_bswap16(color)};
}
static void line(int x,int y,uint16_t color,const char *s){
 while(*s){
  unsigned c=codepoint(&s);
  int width=c<128?8:16;
  if(x+width>312)break;
  put(c,x,y,color);
  x+=width;
 }
}
static int details(const char *s,int page){
 int col=0,row=0;
 while(*s){
  unsigned c=codepoint(&s);
  if(c=='\n'){row++;col=0;continue;}
  int n=c<128?8:16;
  if(col+n>288){row++;col=0;}
  if(row/4==page)put(c,16+col,114+21*(row%4),PALE);
  col+=n;
 }
 return row/4+1;
}
static void flush(void){
 for(int y=0;y<240;y+=STRIP){
  for(int r=0;r<STRIP;r++){
   uint16_t bg=__builtin_bswap16(y+r<32||y+r>=208?0x1229:0x08e5);
   for(int x=0;x<W;x++)pixels[r*W+x]=bg;
  }
  for(int i=0;i<used;i++){
   letter a=letters[i];
   if(a.y>=y+STRIP||a.y+16<=y)continue;
   const uint8_t *bits=font+32*a.id;
   for(int j=0;j<16;j++){
    int r=a.y+j-y;
    if(r<0||r>=STRIP)continue;
    for(int k=0;k<16&&a.x+k<W;k++)
     if(bits[2*j+k/8]&(128>>(k%8)))pixels[r*W+a.x+k]=a.color;
   }
  }
  ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(lcd,0,y,W,y+STRIP,pixels));
  xSemaphoreTake(sent,portMAX_DELAY);
 }
}
int screen_draw(const view_t *v){
 char tmp[80];
 time_t now=time(NULL);
 struct tm t;
 int pages=1;
 used=0;
 line(12,8,JADE,"信铃");
 line(68,8,v->online?WHITE:GOLD,v->info);
 if(v->valid){
  localtime_r(&now,&t);
  strftime(tmp,sizeof tmp,"%H:%M",&t);
  line(264,8,WHITE,tmp);
 }else line(248,8,GOLD,"未校时");
 if(v->count){
  const item_t *x=&v->item;
  localtime_r(&x->due,&t);
  strftime(tmp,sizeof tmp,"%m/%d %H:%M",&t);
  line(16,44,PALE,tmp);
  line(124,44,x->priority==2?RED:JADE,x->priority==2?"紧急":"普通");
  line(184,44,GOLD,v->pending?"待确认同步":v->muted?"本机静音":!v->valid?"等待校时":now>=x->due?"到点提醒":"即将到来");
  snprintf(tmp,sizeof tmp,"%d/%d",v->index+1,v->count);
  line(268,44,WHITE,tmp);
  line(16,78,WHITE,x->title);
  pages=details(x->body,v->page);
  snprintf(tmp,sizeof tmp,"上下翻页 %d/%d   短按静音  长按完成",v->page+1,pages);
  line(10,216,JADE,tmp);
 }else{
  line(16,76,WHITE,v->info[0]=='U'?"请通过 USB 串口配置":"当前没有可显示的事务");
  line(16,110,PALE,v->info[0]=='U'?"运行 setup.py 写入网络和设备密钥":"等待下一次同步");
  line(16,216,JADE,"ESP32-S3   /   ST7789   /   320x240");
 }
 flush();
 return pages;
}

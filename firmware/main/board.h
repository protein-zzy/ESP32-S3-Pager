#pragma once
#include <stdint.h>
#include <time.h>
#include <stdbool.h>
#define PIN_CLK 12
#define PIN_MOSI 11
#define PIN_CS 10
#define PIN_DC 9
#define PIN_RST 8
#define PIN_PREV 4
#define PIN_NEXT 5
#define PIN_OK 6
#define PIN_BUZZ 7
#define LCD_MHZ 20
#define LCD_INVERT 1
#define LCD_MIRROR_X 1
#define LCD_MIRROR_Y 0
#define LCD_BGR 0
#define LCD_X 0
#define LCD_Y 0
#define MAX_ITEMS 32
typedef struct {
 char id[17],title[49],body[385];
 int version,priority;
 time_t due,end;
} item_t;
typedef struct {
 int index,count,page;
 bool online,valid,muted,pending;
 char info[48];
 item_t item;
} view_t;
void screen_init(void);
int screen_draw(const view_t *v);

// Elprisdisplay för Waveshare ESP32-C6-Touch-LCD-1.47
// Sidor (svep i sidled): elpris nu, elbilen, sol och batteri, idag/imorgon, inställningar.
#include <lvgl.h>
#include "board.h"
#include "net.h"
#include "ui.h"

static const uint32_t HOME_AFTER = 60000;   // tillbaka till prissidan efter en minut utan beröring

static Model model;
static lv_color_t buf[LCD_W * 40];
static SemaphoreHandle_t uiMtx;             // LVGL används av loop() och av webbsidan

static void flush(lv_disp_drv_t *d, const lv_area_t *a, lv_color_t *px) {
  boardDraw(a->x1, a->y1, a->x2, a->y2, (const uint8_t *)px);
  lv_disp_flush_ready(d);
}
static void touch(lv_indev_drv_t *, lv_indev_data_t *d) {
  int x, y;
  d->state = boardTouch(&x, &y) ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  d->point.x = x; d->point.y = y;
}

static void refresh() {
  static bool flip = model.cfg.flip;
  netCopy(model);
  if (model.cfg.flip != flip) { flip = model.cfg.flip; boardFlip(flip); lv_obj_invalidate(lv_scr_act()); }
  uiUpdate(model, time(nullptr));
}

void setup() {
  Serial.begin(115200);
  netBegin();
  netCopy(model);
  boardInit(model.cfg.flip, model.cfg.brightness);

  lv_init();
  static lv_disp_draw_buf_t db;
  lv_disp_draw_buf_init(&db, buf, nullptr, LCD_W * 40);
  static lv_disp_drv_t dd;
  lv_disp_drv_init(&dd);
  dd.hor_res = LCD_W; dd.ver_res = LCD_H; dd.flush_cb = flush; dd.draw_buf = &db;
  lv_disp_drv_register(&dd);
  static lv_indev_drv_t id;
  lv_indev_drv_init(&id);
  id.type = LV_INDEV_TYPE_POINTER; id.read_cb = touch;
  lv_indev_drv_register(&id);

  UiActions a;
  a.setArea = [](uint8_t v) { netSetArea(v); refresh(); };
  a.setVat = [](bool v) { netSetVat(v); refresh(); };
  a.setBrightness = [](uint8_t v) { boardBrightness(v); netSetBrightness(v); refresh(); };
  a.charge = [](bool v) { netCharge(v); refresh(); };
  a.update = [] { netUpdate(); refresh(); };
  uiInit(a);
  uiMtx = xSemaphoreCreateMutex();
  netScreen = [](int page, std::string &svg) { xSemaphoreTake(uiMtx, portMAX_DELAY); uiSvg(page, svg); xSemaphoreGive(uiMtx); };
  netPress = [](int page, int key, const char *label) {
    xSemaphoreTake(uiMtx, portMAX_DELAY); bool ok = uiPress(page, key, label); xSemaphoreGive(uiMtx);
    return ok;
  };
}

void loop() {
  static uint32_t tick = millis(), drawn = 0;
  uint32_t now = millis();
  xSemaphoreTake(uiMtx, portMAX_DELAY);
  lv_tick_inc(now - tick); tick = now;
  if (!drawn || now - drawn >= 1000) { drawn = now; refresh(); }
  if (lv_disp_get_inactive_time(nullptr) > HOME_AFTER) uiGoHome();
  lv_timer_handler();
  xSemaphoreGive(uiMtx);
  delay(5);
}

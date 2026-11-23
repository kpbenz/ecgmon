#pragma once
#include <stdint.h>
typedef struct _screen_context *screen_context_t;
typedef struct _screen_display *screen_display_t;
typedef struct _screen_window  *screen_window_t;
typedef struct _screen_buffer  *screen_buffer_t;
typedef struct _screen_event   *screen_event_t;
enum { SCREEN_APPLICATION_CONTEXT = 0 };
enum { SCREEN_EVENT_NONE = 0, SCREEN_EVENT_CLOSE = 3, SCREEN_EVENT_KEYBOARD = 7 };
enum { SCREEN_FORMAT_RGBX8888 = 9 };
enum { SCREEN_USAGE_READ = 1, SCREEN_USAGE_WRITE = 2, SCREEN_USAGE_NATIVE = 8 };
enum {
  SCREEN_PROPERTY_BUFFER_SIZE = 5, SCREEN_PROPERTY_DISPLAY_COUNT = 59,
  SCREEN_PROPERTY_DISPLAYS = 60, SCREEN_PROPERTY_FLAGS = 17,
  SCREEN_PROPERTY_FORMAT = 14, SCREEN_PROPERTY_ID_STRING = 20,
  SCREEN_PROPERTY_POINTER = 34, SCREEN_PROPERTY_POSITION = 35,
  SCREEN_PROPERTY_RENDER_BUFFERS = 37, SCREEN_PROPERTY_SIZE = 40,
  SCREEN_PROPERTY_STRIDE = 44, SCREEN_PROPERTY_SWAP_INTERVAL = 45,
  SCREEN_PROPERTY_SYM = 46, SCREEN_PROPERTY_TYPE = 47,
  SCREEN_PROPERTY_USAGE = 48, SCREEN_PROPERTY_ZORDER = 51
};
int screen_create_context(screen_context_t *pctx, int flags);
int screen_destroy_context(screen_context_t ctx);
int screen_get_context_property_iv(screen_context_t ctx, int pname, int *param);
int screen_get_context_property_pv(screen_context_t ctx, int pname, void **param);
int screen_get_display_property_iv(screen_display_t disp, int pname, int *param);
int screen_create_window(screen_window_t *pwin, screen_context_t ctx);
int screen_destroy_window(screen_window_t win);
int screen_set_window_property_iv(screen_window_t win, int pname, const int *param);
int screen_set_window_property_cv(screen_window_t win, int pname, int len, const char *param);
int screen_get_window_property_pv(screen_window_t win, int pname, void **param);
int screen_create_window_buffers(screen_window_t win, int count);
int screen_get_buffer_property_iv(screen_buffer_t buf, int pname, int *param);
int screen_get_buffer_property_pv(screen_buffer_t buf, int pname, void **param);
int screen_post_window(screen_window_t win, screen_buffer_t buf, int count, const int *dirty_rects, int flags);
int screen_create_event(screen_event_t *pev);
int screen_destroy_event(screen_event_t ev);
int screen_get_event(screen_context_t ctx, screen_event_t ev, uint64_t timeout);
int screen_get_event_property_iv(screen_event_t ev, int pname, int *param);

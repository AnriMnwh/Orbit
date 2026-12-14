/* Shared between watchface.c and face_picker.c; nothing else includes this. */
#pragma once

#include "ui.h"

typedef struct {
    lv_obj_t *root;
    lv_obj_t *hours, *minutes, *time, *date;
    lv_obj_t *comp_box[2], *comp_bar[2], *comp_text[2], *comp_icon[2];
    lv_obj_t *mod_title, *mod_sub;
    lv_obj_t *status, *status_icon, *status_lbl;
    lv_obj_t *analog, *charge_arc, *charge_text;
    lv_obj_t *custom_fx, *custom_clock, *rim_box;
    char rim_last[32];
    uint8_t face;
    uint8_t style;
    bool ambient;
    bool edit_comps;
    bool custom_sec_tick;
    int photo_index;
    const app_t *last_ongoing_app;
    bool has_ongoing;
} face_t;

extern bool wf_previewing;

void wf_build(face_t *f, lv_obj_t *root, uint8_t face, bool ambient);
void wf_build_opts(face_t *f, lv_obj_t *root, uint8_t face, uint8_t style, bool ambient, bool edit_comps);
int wf_visible_face_count(void);
int wf_photo_index(void);

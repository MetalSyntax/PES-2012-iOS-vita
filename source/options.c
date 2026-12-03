// Menú de opciones de video (SELECT+START), al estilo del de Zenonia2-vita: panel con la fuente 8x8 de PSPSDK
// dibujado en una textura, abajo de la pantalla para ver el efecto del filtro en vivo. El juego queda en pausa
// (gles_present no vuelve hasta cerrar). Se guarda en DATA_PATH options.txt, editable a mano:
//     filter=sharp      (bilinear | sharp | pixel; pixel solo si PORT_2D)
//     msaa=0            (0 | 2 | 4; se aplica al reiniciar)
//     rotation=1        (0 sin girar, 1 landscape-right, 2 landscape-left)
//     stretch=0         (1 = pantalla completa)
#include <psp2/ctrl.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include "hle.h"
#include "log.h"
#include "options.h"

#ifndef PORT_2D
#define PORT_2D 0 // port_config.h: 1 = juego 2D, habilita el filtro "pixel" (vecino más cercano)
#endif
#ifndef PORT_STRETCH
#define PORT_STRETCH 0
#endif
#define OPTIONS_PATH DATA_PATH "options.txt"

extern const unsigned char font8x8[];
extern int port_rotation;

int opt_filter = FILTER_SHARP, opt_msaa = 0, opt_msaa_active = 0, opt_stretch = PORT_STRETCH, opt_hide_controls = 0;
static volatile int open_req, active;

static const char *filter_names[] = {"bilinear", "sharp", "pixel"};
static const char *filter_labels[] = {"BILINEAR (SMOOTH)", "SHARP BILINEAR", "PIXEL (NEAREST)"};
static const char *rot_labels[] = {"NONE", "LANDSCAPE RIGHT", "LANDSCAPE LEFT"};

// ---------------------------------------------------------------- FPS (contador y límite), igual que HAWX-vita
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

int opt_show_fps = 0, opt_fps_cap = 0;

// Una sola fila del menú: OFF / contador / límite 30 / los dos. En options.txt: show_fps=0|1, fps_cap=0|30.
static int fps_state(void) { return !!opt_show_fps + (opt_fps_cap ? 2 : 0); }
static const char *fps_label(void) {
    static const char *l[] = {"OFF", "COUNTER", "LIMIT 30", "COUNTER + LIMIT 30"};
    return l[fps_state()];
}
static void fps_cycle(int d) {
    int s = (fps_state() + d + 4) % 4;
    opt_show_fps = s & 1, opt_fps_cap = s & 2 ? 30 : 0;
}
static void fps_load(void) {
    FILE *f = fopen(OPTIONS_PATH, "r");
    char line[64];
    int v;
    while (f && fgets(line, sizeof(line), f))
        if (sscanf(line, "show_fps=%d", &v) == 1)
            opt_show_fps = !!v;
        else if (sscanf(line, "fps_cap=%d", &v) == 1)
            opt_fps_cap = v == 30 ? 30 : 0;
    if (f)
        fclose(f);
}
static void fps_save(FILE *f) { fprintf(f, "show_fps=%d\nfps_cap=%d\n", opt_show_fps, opt_fps_cap); }

// gles_present, justo antes del swap (proyección 0..960 x 0..544, y hacia abajo)
void options_frame(void) {
    static uint64_t t0, last;
    static int frames, shown;
    static GLuint fps_tex;
    static uint32_t fps_px[64 * 8];
    uint64_t now = sceKernelGetProcessTimeWide();
    frames++;
    if (!t0)
        t0 = now;
    else if (now - t0 >= 1000000) {
        shown = (int)(frames * 1e6 / (now - t0) + 0.5);
        frames = 0, t0 = now;
    }
    if (opt_show_fps) {
        char s[16];
        snprintf(s, sizeof(s), "%d FPS", shown);
        for (int i = 0; i < 64 * 8; i++)
            fps_px[i] = 0xA0000000;
        for (int k = 0, x = 0; s[k] && x + 8 <= 64; k++, x += 8)
            for (int r = 0; r < 8; r++)
                for (int col = 0; col < 8; col++)
                    if (font8x8[(unsigned char)s[k] * 8 + r] & (0x80 >> col))
                        fps_px[r * 64 + x + col] = 0xFF40FF40;
        if (!fps_tex) {
            glGenTextures(1, &fps_tex);
            glBindTexture(GL_TEXTURE_2D, fps_tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        }
        glBindTexture(GL_TEXTURE_2D, fps_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, fps_px);
        static const float xy[] = {4, 4, 132, 4, 4, 20, 132, 20};
        static const float uv[] = {0, 0, 1, 0, 0, 1, 1, 1};
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glVertexPointer(2, GL_FLOAT, 0, xy);
        glTexCoordPointer(2, GL_FLOAT, 0, uv);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glDisable(GL_BLEND);
    }
    if (opt_fps_cap) {
        uint64_t frame_us = 1000000 / opt_fps_cap;
        if (last && now - last < frame_us)
            sceKernelDelayThread(frame_us - (now - last));
        last = sceKernelGetProcessTimeWide();
    }
}

void options_load(void) {
    fps_load();
    FILE *f = fopen(OPTIONS_PATH, "r");
    if (f) {
        char line[64], s[16];
        int v;
        while (fgets(line, sizeof(line), f)) {
            if (sscanf(line, "filter=%15s", s) == 1) {
                for (int i = 0; i < 3; i++)
                    if (!strcmp(s, filter_names[i]))
                        opt_filter = i;
            } else if (sscanf(line, "msaa=%d", &v) == 1 && (v == 0 || v == 2 || v == 4))
                opt_msaa = v;
            else if (sscanf(line, "rotation=%d", &v) == 1 && v >= 0 && v <= 2)
                port_rotation = v;
            else if (sscanf(line, "stretch=%d", &v) == 1)
                opt_stretch = !!v;
            else if (sscanf(line, "hide_controls=%d", &v) == 1)
                opt_hide_controls = !!v;
        }
        fclose(f);
    }
    if (opt_filter == FILTER_PIXEL && !PORT_2D)
        opt_filter = FILTER_SHARP;
    opt_msaa_active = opt_msaa;
    l_info("options.txt: filtro %s, MSAA %dx, rotación %d, pantalla completa %d, ocultar controles %d",
           filter_names[opt_filter], opt_msaa, port_rotation, opt_stretch, opt_hide_controls);
}

static void options_save(void) {
    FILE *f = fopen(OPTIONS_PATH, "w");
    if (!f)
        return;
    fprintf(f, "filter=%s\nmsaa=%d\nrotation=%d\nstretch=%d\nhide_controls=%d\n", filter_names[opt_filter], opt_msaa,
            port_rotation, opt_stretch, opt_hide_controls);
    fps_save(f);
    fclose(f);
}

void options_toggle_hide_controls(void) {
    opt_hide_controls = !opt_hide_controls;
    options_save();
    l_info("controles virtuales: %s", opt_hide_controls ? "ocultos (0% opacidad)" : "visibles");
}

int options_msaa_mode(void) {
    return opt_msaa == 4 ? SCE_GXM_MULTISAMPLE_4X : opt_msaa == 2 ? SCE_GXM_MULTISAMPLE_2X : SCE_GXM_MULTISAMPLE_NONE;
}

void options_open(void) { open_req = 1; }
int options_pending(void) { return open_req; }
int options_active(void) { return active; }

// ---------------------------------------------------------------- panel

enum { ROW_SIZE, ROW_FILTER, ROW_MSAA, ROW_ROT, ROW_FPS, ROW_HIDE, ROWS };
#define PW 480
#define PH 160
static uint32_t px[PW * PH]; // ABGR (GL_RGBA/UNSIGNED_BYTE en little endian)
static GLuint tex;
static int cursor;

#define C_BG 0xFF201008
#define C_SEL 0xFF603818
#define C_TEXT 0xFFE0E0E0
#define C_DIM 0xFF909090
#define C_HEAD 0xFF40C0FF

static void fill(int y, int h, uint32_t c) {
    for (int i = y * PW; i < (y + h) * PW; i++)
        px[i] = c;
}
static void text(int x, int y, uint32_t c, const char *s) {
    for (; *s && x + 8 <= PW; s++, x += 8)
        for (int r = 0; r < 8; r++) {
            unsigned char bits = font8x8[(unsigned char)*s * 8 + r];
            for (int col = 0; col < 8; col++)
                if (bits & (0x80 >> col))
                    px[(y + r) * PW + x + col] = c;
        }
}

static void render(void) {
    static const char *labels[ROWS] = {"Screen size", "Screen filter", "Anti-aliasing (MSAA)", "Rotation",
                                       "FPS counter / limit", "Virtual controls"};
    char val[48];
    fill(0, PH, C_BG);
    text(16, 8, C_HEAD, "VIDEO OPTIONS");
    for (int r = 0; r < ROWS; r++) {
        int y = 28 + r * 16;
        if (r == cursor)
            fill(y - 4, 16, C_SEL);
        text(16, y, C_TEXT, labels[r]);
        if (r == ROW_SIZE)
            strcpy(val, opt_stretch ? "FULL SCREEN" : "ORIGINAL ASPECT");
        else if (r == ROW_FILTER)
            strcpy(val, filter_labels[opt_filter]);
        else if (r == ROW_MSAA)
            snprintf(val, sizeof(val), "%s%s", opt_msaa == 4 ? "4X" : opt_msaa == 2 ? "2X" : "OFF",
                     opt_msaa != opt_msaa_active ? " (RESTART)" : "");
        else if (r == ROW_FPS)
            strcpy(val, fps_label());
        else if (r == ROW_HIDE)
            strcpy(val, opt_hide_controls ? "HIDDEN (0% OPACITY)" : "VISIBLE");
        else
            strcpy(val, rot_labels[port_rotation]);
        text(208, y, C_TEXT, val);
    }
    text(16, 132, C_DIM, "LEFT/RIGHT or X change   O save & close");
    text(16, 144, C_DIM, opt_msaa != opt_msaa_active ? "MSAA applies after restarting the game"
                                                    : "L+R in game toggles virtual controls");
}

static void change(int row, int d) {
    if (row == ROW_SIZE)
        opt_stretch = !opt_stretch;
    else if (row == ROW_FILTER) {
        int n = PORT_2D ? 3 : 2;
        opt_filter = (opt_filter + d + n) % n;
    } else if (row == ROW_MSAA) {
        static const int v[] = {0, 2, 4};
        int i = opt_msaa / 2; // 0,2,4 -> 0,1,2
        opt_msaa = v[(i + d + 3) % 3];
    } else if (row == ROW_FPS)
        fps_cycle(d);
    else if (row == ROW_HIDE)
        opt_hide_controls = !opt_hide_controls;
    else
        port_rotation = (port_rotation + d + 3) % 3;
}

static void draw_panel(void) {
    if (!tex) {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    render();
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, PW, PH, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    // x2 en la franja de abajo (960x224); la proyección del present es 0..960 x 0..544 con y hacia abajo
    static const float xy[] = {0, 544 - PH * 2, 960, 544 - PH * 2, 0, 544, 960, 544};
    static const float uv[] = {0, 0, 1, 0, 0, 1, 1, 1};
    glVertexPointer(2, GL_FLOAT, 0, xy);
    glTexCoordPointer(2, GL_FLOAT, 0, uv);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static uint32_t pad(void) {
    SceCtrlData c;
    sceCtrlPeekBufferPositive(0, &c, 1);
    return c.buttons;
}

void options_run(void (*draw_game)(void)) {
    open_req = 0, active = 1;
    uint32_t prev = pad(); // SELECT+START siguen apretados
    l_info("menú de opciones abierto");
    for (;;) {
        uint32_t b = pad(), p = b & ~prev;
        prev = b;
        if (p & (SCE_CTRL_CIRCLE | SCE_CTRL_START))
            break;
        if (p & SCE_CTRL_UP)
            cursor = (cursor + ROWS - 1) % ROWS;
        if (p & SCE_CTRL_DOWN)
            cursor = (cursor + 1) % ROWS;
        if (p & (SCE_CTRL_RIGHT | SCE_CTRL_CROSS))
            change(cursor, 1);
        if (p & SCE_CTRL_LEFT)
            change(cursor, -1);
        draw_panel();
        vglSwapBuffers(GL_FALSE);
        draw_game(); // filtro/rotación nuevos en vivo
    }
    options_save();
    active = 0; // antes de esperar a soltar: ya no hay riesgo de cuelgue largo
    l_info("opciones: filtro %s, MSAA %dx (activo %dx), rotación %d, pantalla completa %d", filter_names[opt_filter],
           opt_msaa, opt_msaa_active, port_rotation, opt_stretch);
    // no devolver el botón de cierre al juego (input.c lo leería como toque)
    while (pad()) {
        vglSwapBuffers(GL_FALSE);
        draw_game();
    }
}

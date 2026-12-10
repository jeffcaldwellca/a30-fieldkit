#include "qr.h"
#include <string.h>
#include "gfx.h"
#include "qrcodegen.h"

#define QUIET 4

int qr_draw(fk_canvas *c, int x, int y, int max_px, const char *text) {
    static uint8_t data[qrcodegen_BUFFER_LEN_MAX];
    static uint8_t qr[qrcodegen_BUFFER_LEN_MAX];
    size_t len = text ? strlen(text) : 0;
    if (!c || len == 0 || len > sizeof data) return -1;
    memcpy(data, text, len);
    if (!qrcodegen_encodeBinary(data, len, qr, qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN,
                                qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true))
        return -1;
    int size = qrcodegen_getSize(qr);
    int scale = max_px / (size + 2 * QUIET);
    if (scale < 1) return -1;
    int side = (size + 2 * QUIET) * scale;
    gfx_fill(c, x, y, side, side, 0xFFFFFF);
    for (int my = 0; my < size; my++)
        for (int mx = 0; mx < size; mx++)
            if (qrcodegen_getModule(qr, mx, my))
                gfx_fill(c, x + (mx + QUIET) * scale, y + (my + QUIET) * scale, scale, scale, 0x000000);
    return side;
}

#ifndef FK_QR_H
#define FK_QR_H
#include "fk.h"

/* Draws a QR code of text (byte mode, medium error correction) with a 4-module
 * quiet zone at (x, y): black modules on white, at the largest whole-pixel
 * module size that fits in max_px. Returns the side length drawn in pixels, or
 * -1 if it won't fit or can't be encoded. */
int qr_draw(fk_canvas *c, int x, int y, int max_px, const char *text);
#endif

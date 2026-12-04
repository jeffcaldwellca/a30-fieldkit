/* Temporary test-card main (replaced in Task 6). */
#include "platform.h"
#include "gfx.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    fk_config cfg;
#ifdef __linux__
    config_defaults(&cfg, 1);
#else
    config_defaults(&cfg, 0);
#endif
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--app-dir") && i + 1 < argc) snprintf(cfg.app_dir, sizeof cfg.app_dir, "%s", argv[++i]);
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--probe")) return plat_probe(&cfg);
    if (plat_init(&cfg)) return 1;
    fk_canvas *c = gfx_canvas_new(FK_W, FK_H);
    gfx_fill(c, 0, 0, FK_W, FK_H, FK_BG);
    gfx_text(c, 16, 16, "Field Kit test card - Escape/Menu quits", FK_ACCENT, FK_BG);
    for (int i = 0; i < 26; i++) gfx_glyph(c, 16 + i * 8, 48, 'A' + i, FK_FG, FK_BG);
    for (;;) {
        plat_present(c);
        fk_input in[8];
        int n = plat_poll(in, 8, 100, NULL, 0);
        for (int i = 0; i < n; i++)
            if (in[i].kind == FK_IN_QUIT || (in[i].kind == FK_IN_BUTTON && in[i].btn == FK_BTN_MENU)) goto done;
    }
done:
    gfx_canvas_free(c);
    plat_shutdown();
    return 0;
}

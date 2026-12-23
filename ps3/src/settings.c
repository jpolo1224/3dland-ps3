#include "settings.h"
#include <stdio.h>
#include <string.h>
#define FILE_AT "/dev_hdd0/game/SM3LPS301/USRDIR/settings.txt"
static const char *const off_on[] = { "Off", "On" }, *const lines[] = { "720p", "1080p" }, *const rate[] = { "30 fps", "60 fps" }, *const shape[] = { "16:9", "4:3" }, *const edges[] = { "Off", "2x", "4x" },
    *const item[] = { "Hidden", "Top middle", "Bottom left", "Bottom right", "Bottom middle" }, *const shown[] = { "Hidden", "Shown" },
    *const buttons[] = { "Nothing", "A (jump, OK)", "B (jump, back)", "X (dash)", "Y (dash)", "L (crouch)", "R (crouch)" };
int set[S_COUNT];
const Setting settings[S_COUNT] = {
    [S_VOLUME] = { "volume", "Volume", 0, 100, 5, 100, 0 }, [S_TWO_SCREENS] = { "two_screens", "3DS mode (both screens)", 0, 1, 1, 0, off_on },
    [S_LINES] = { "resolution", "Resolution", 0, 1, 1, 0, lines }, [S_FPS60] = { "fps60", "Frame rate", 0, 1, 1, 1, rate }, [S_SHAPE] = { "shape", "Television", 0, 1, 1, 0, shape }, [S_AA] = { "antialiasing", "Anti-aliasing", 0, 2, 1, 0, edges },
    [S_BRIGHT] = { "brightness", "Brightness", 50, 150, 5, 100, 0 }, [S_CONTRAST] = { "contrast", "Contrast", 50, 150, 5, 100, 0 }, [S_COLOUR] = { "saturation", "Saturation", 0, 200, 10, 100, 0 },
    [S_ZOOM] = { "camera_zoom", "Camera zoom", 70, 150, 5, 100, 0 }, [S_FOG] = { "fog", "Fog", 0, 1, 1, 1, off_on }, [S_SHOW_FPS] = { "show_fps", "FPS counter", 0, 1, 1, 0, off_on },
    [S_HUD_ITEM] = { "hud_item", "Stocked item", 0, 4, 1, 1, item }, [S_HUD_NAME] = { "hud_name", "Course name", 0, 1, 1, 1, shown }, [S_HUD_MEDALS] = { "hud_medals", "Star medals", 0, 1, 1, 1, shown }, [S_HUD_LIVES] = { "hud_lives", "Lives", 0, 1, 1, 1, shown },
    [S_HUD_SIZE] = { "hud_size", "Size", 50, 150, 5, 100, 0 }, [S_MENU_SIZE] = { "menu_size", "Size of the game's menus", 60, 100, 5, 90, 0 }, [S_DIM] = { "dim", "Dim the game behind menus", 0, 80, 5, 50, 0 },
    [S_STICK] = { "right_stick", "Right stick turns the camera", 0, 1, 1, 1, off_on }, [S_STICK_TURNED] = { "right_stick_turned", "Turn the other way", 0, 1, 1, 0, off_on }, [S_DEAD] = { "dead_zone", "Stick dead zone", 5, 50, 5, 20, 0 },
    [S_RUMBLE] = { "vibration", "Vibration", 0, 1, 1, 1, off_on }, [S_RUMBLE_SIZE] = { "vibration_strength", "Vibration strength", 10, 100, 10, 100, 0 },
    [S_CROSS] = { "cross", "Cross", 0, 6, 1, 1, buttons }, [S_CIRCLE] = { "circle", "Circle", 0, 6, 1, 2, buttons }, [S_SQUARE] = { "square", "Square", 0, 6, 1, 4, buttons }, [S_TRIANGLE] = { "triangle", "Triangle", 0, 6, 1, 3, buttons },
    [S_L1] = { "l1", "L1", 0, 6, 1, 5, buttons }, [S_R1] = { "r1", "R1", 0, 6, 1, 6, buttons }, [S_L2] = { "l2", "L2", 0, 6, 1, 5, buttons }, [S_R2] = { "r2", "R2", 0, 6, 1, 6, buttons },
    [S_INVINCIBLE] = { "invincible", "Invincible", 0, 1, 1, 0, off_on }, [S_LIVES] = { "infinite_lives", "Infinite lives", 0, 1, 1, 0, off_on }, [S_TIMER] = { "stop_timer", "Stop the timer", 0, 1, 1, 0, off_on },
    [S_HD] = { "hd_textures", "HD textures", 0, 1, 1, 1, off_on }, [S_COOP] = { "coop", "Two players", 0, 1, 1, 0, off_on },
};
void settings_standard(int from, int to) { for (int i = from; i <= to; i++) set[i] = settings[i].standard; }
void settings_load(void) {
    settings_standard(0, S_COUNT - 1); FILE *f = fopen(FILE_AT, "rb"); if (!f) return; char line[128], key[64]; int v;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "%63s %d", key, &v) == 2) for (int i = 0; i < S_COUNT; i++) if (!strcmp(key, settings[i].key) && v >= settings[i].low && v <= settings[i].high) set[i] = v;
    fclose(f);
}
void settings_save(void) { FILE *f = fopen(FILE_AT ".part", "wb"); if (!f) return; for (int i = 0; i < S_COUNT; i++) fprintf(f, "%s %d\n", settings[i].key, set[i]); if (!fclose(f)) { remove(FILE_AT); rename(FILE_AT ".part", FILE_AT); } }

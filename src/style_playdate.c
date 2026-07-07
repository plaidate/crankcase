// style_playdate.c — raygui theme: Playdate LCD paper/ink with yellow accent
#include "crankcase.h"
#include "raygui.h"

#define PAPER    0xB0AEA7FF
#define PAPER_HI 0xC2C0B9FF
#define PAPER_LO 0x9E9C95FF
#define INK      0x322F28FF
#define INK_SOFT 0x6E6A60FF
#define PD_YELLOW 0xFFC500FF

void cc_style_apply(void)
{
    GuiLoadStyleDefault();

    // Base properties on DEFAULT propagate to every control
    GuiSetStyle(DEFAULT, BORDER_COLOR_NORMAL, INK);
    GuiSetStyle(DEFAULT, BASE_COLOR_NORMAL, PAPER);
    GuiSetStyle(DEFAULT, TEXT_COLOR_NORMAL, INK);
    GuiSetStyle(DEFAULT, BORDER_COLOR_FOCUSED, INK);
    GuiSetStyle(DEFAULT, BASE_COLOR_FOCUSED, PD_YELLOW);
    GuiSetStyle(DEFAULT, TEXT_COLOR_FOCUSED, INK);
    GuiSetStyle(DEFAULT, BORDER_COLOR_PRESSED, INK);
    GuiSetStyle(DEFAULT, BASE_COLOR_PRESSED, INK);
    GuiSetStyle(DEFAULT, TEXT_COLOR_PRESSED, PAPER);
    GuiSetStyle(DEFAULT, BORDER_COLOR_DISABLED, INK_SOFT);
    GuiSetStyle(DEFAULT, BASE_COLOR_DISABLED, PAPER_LO);
    GuiSetStyle(DEFAULT, TEXT_COLOR_DISABLED, INK_SOFT);
    GuiSetStyle(DEFAULT, BORDER_WIDTH, 2);

    GuiSetStyle(DEFAULT, BACKGROUND_COLOR, PAPER);
    GuiSetStyle(DEFAULT, LINE_COLOR, INK);
    GuiSetStyle(DEFAULT, TEXT_SIZE, 20);       // 2x the default bitmap font: chunky
    GuiSetStyle(DEFAULT, TEXT_SPACING, 2);

    GuiSetStyle(BUTTON, TEXT_ALIGNMENT, TEXT_ALIGN_CENTER);
    GuiSetStyle(LABEL, TEXT_COLOR_NORMAL, INK);
    GuiSetStyle(STATUSBAR, BASE_COLOR_NORMAL, PAPER_LO);
    GuiSetStyle(STATUSBAR, TEXT_COLOR_NORMAL, INK);
}

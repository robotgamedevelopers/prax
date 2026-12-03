#include "pr/font_android.h"

int prTestFontAndroidCApi(void);

// The public headers compile as C, and the build has the backend by its name. Creating the system would read /system,
// outside the tests' directory, so the tests create it over trees of their own instead.
int prTestFontAndroidCApi(void) {
    PrFontSystem* (*create)(void) = prFontAndroidCreate;
    if (create == NULL || !prFontSystemBackendIsBuilt(PrFontSystemBackend_Android))
        return 1;
    return prFontSystemBackendFromName(prFontSystemBackendName(PrFontSystemBackend_Android)) !=
        PrFontSystemBackend_Android;
}

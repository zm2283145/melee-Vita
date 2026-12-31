#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/tobj.h>
#include <string.h>
#include "vita_pause_buttons.inc"

static HSD_ImageDesc exit_desc, retry_desc;
static u8 exit_pixels[128 * 36], retry_pixels[80 * 36];

static void pause_button(HSD_JObj* joint, HSD_ImageDesc* image, u8* pixels,
                         const u8* buttons, unsigned width, unsigned left, unsigned right)
{
    HSD_DObj* d = joint->u.dobj;
    HSD_TObj* layer = d && d->mobj ? d->mobj->tobj : NULL;
    HSD_ImageDesc* src = layer ? layer->imagedesc : NULL;
    if (!src || !src->image_ptr || src->width != width || src->height != 36 ||
        src->format != GX_TF_IA4)
        OSPanic(__FILE__, __LINE__, "invalid pause button texture");
    if (src != image) {
        unsigned stride = (width + 7) & ~7u;
        *image = *src;
        image->image_ptr = pixels;
        image->mipmap = 0;
        image->minLOD = image->maxLOD = 0;
        memcpy(pixels, src->image_ptr, stride * 36);
        // Keep the disc frame and lettering outside the IA4 button row.
        for (unsigned y = 0; y < 20; ++y)
            for (unsigned x = left; x < right; ++x) {
                unsigned i = (y / 4) * stride * 4 + (x / 8) * 32 + (y % 4) * 8 + x % 8;
                pixels[i] = buttons[i];
            }
        layer->imagedesc = image;
    }
    d->mobj->mat->diffuse = (GXColor){255, 255, 255, 255};
}

static void pause_buttons(void)
{
    pause_button(lbl_80479B10.lras, &exit_desc, exit_pixels, gmPause_VitaExitPrompt, 124, 7, 121);
    // startup.c maps Select to Z. The scene's flags control retry visibility.
    pause_button(lbl_80479B10.z, &retry_desc, retry_pixels, gmPause_VitaRetryPrompt, 80, 12, 66);
}

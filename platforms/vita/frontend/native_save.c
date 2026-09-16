#include "native_save.h"

#include "../vita_log.h"

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define SAVE_MAGIC "MLVSAVE\0"
#define SAVE_VERSION 1u
/* Size of Melee's game-data card file (5 blocks of 8192 bytes, minus the
 * GameCube directory entry) rounded to the card sector. */
#define SAVE_PAYLOAD_SIZE (5u * 8192u)
#define SAVE_TEMP_PATH MELEE_VITA_SAVE_DIRECTORY "/gamedata.tmp"

struct save_header {
    char magic[8];
    uint32_t version;
    uint32_t payload_size;
    uint32_t checksum;
    uint32_t reserved;
};

static uint32_t checksum(const unsigned char* data, uint32_t size)
{
    uint32_t hash = UINT32_C(2166136261);
    for (uint32_t i = 0u; i < size; ++i) {
        hash ^= data[i];
        hash *= UINT32_C(16777619);
    }
    return hash;
}

bool melee_vita_save_exists(void)
{
    SceUID fd = sceIoOpen(MELEE_VITA_SAVE_PATH, SCE_O_RDONLY, 0);
    if (fd < 0) return false;
    struct save_header header;
    bool valid = sceIoRead(fd, &header, sizeof(header)) == sizeof(header) &&
        memcmp(header.magic, SAVE_MAGIC, sizeof(header.magic)) == 0 &&
        header.version == SAVE_VERSION &&
        header.payload_size == SAVE_PAYLOAD_SIZE;
    if (valid) {
        unsigned char* payload = malloc(header.payload_size);
        valid = payload != NULL &&
            sceIoRead(fd, payload, header.payload_size) ==
                (int) header.payload_size &&
            checksum(payload, header.payload_size) == header.checksum;
        free(payload);
    }
    sceIoClose(fd);
    melee_vita_log_info("FRONTEND save check path=%s valid=%u",
                        MELEE_VITA_SAVE_PATH, valid ? 1u : 0u);
    return valid;
}

int melee_vita_save_create(void)
{
    sceIoMkdir("ux0:data/melee", 0777);
    sceIoMkdir(MELEE_VITA_SAVE_DIRECTORY, 0777);

    unsigned char* payload = calloc(1u, SAVE_PAYLOAD_SIZE);
    if (payload == NULL) return -1;
    struct save_header header;
    memset(&header, 0, sizeof(header));
    memcpy(header.magic, SAVE_MAGIC, sizeof(header.magic));
    header.version = SAVE_VERSION;
    header.payload_size = SAVE_PAYLOAD_SIZE;
    header.checksum = checksum(payload, SAVE_PAYLOAD_SIZE);

    int result = 0;
    SceUID fd = sceIoOpen(SAVE_TEMP_PATH,
                          SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) {
        result = fd;
    } else {
        if (sceIoWrite(fd, &header, sizeof(header)) != sizeof(header) ||
            sceIoWrite(fd, payload, SAVE_PAYLOAD_SIZE) !=
                (int) SAVE_PAYLOAD_SIZE)
            result = -2;
        sceIoClose(fd);
    }
    free(payload);
    if (result == 0) {
        /* Replace atomically so an interrupted write never looks valid. */
        sceIoRemove(MELEE_VITA_SAVE_PATH);
        result = sceIoRename(SAVE_TEMP_PATH, MELEE_VITA_SAVE_PATH);
    }
    melee_vita_log_info("FRONTEND save create result=0x%08x",
                        (unsigned int) result);
    return result < 0 ? result : 0;
}

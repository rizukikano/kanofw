#include <string.h>

#include "check.h"
#include "save_file.h"

enum {
    DISK_SECTORS = 64
};

static uint8_t disk[DISK_SECTORS][SAVE_SECTOR_BYTES];
static int writes;
static int fail_write_at;
static int corrupt_write_at;
static int idles;
static int writes_outside;
static uint32_t sectors[SAVE_FILE_SECTORS];
static SavedImage image;

static bool owned(uint32_t sector)
{
    for (int index = 0; index < SAVE_FILE_SECTORS; index++) {
        if (sectors[index] == sector) {
            return true;
        }
    }
    return false;
}

static bool read_sector(void *context, uint32_t sector, void *buffer)
{
    (void)context;
    memcpy(buffer, disk[sector], SAVE_SECTOR_BYTES);
    return true;
}

static bool write_sector(void *context, uint32_t sector, const void *buffer)
{
    (void)context;
    writes++;
    if (!owned(sector)) {
        writes_outside++;
    }
    if (writes == fail_write_at) {
        return false;
    }
    memcpy(disk[sector], buffer, SAVE_SECTOR_BYTES);
    if (writes == corrupt_write_at) {
        disk[sector][100] ^= 0x40;
    }
    return true;
}

static void idle(void *context)
{
    (void)context;
    idles++;
}

static SaveFile fresh(void)
{
    memset(disk, 0, sizeof disk);
    writes = 0;
    fail_write_at = 0;
    corrupt_write_at = 0;
    idles = 0;
    writes_outside = 0;
    for (int index = 0; index < SAVE_FILE_SECTORS; index++) {
        sectors[index] = (uint32_t)(5 + index * 3);
    }
    SaveFile file;
    save_file_init(&file, (SaveDevice){read_sector, write_sector, idle, 0}, sectors);
    return file;
}

static void fill(uint8_t volume, uint32_t likes)
{
    memset(&image, 0, sizeof image);
    image.volume = volume;
    image.repeat = 2;
    image.shuffle = 1;
    image.resume_id = 0xABCD0000u + volume;
    image.resume_ms = 123456;
    image.like_count = likes;
    for (uint32_t index = 0; index < likes; index++) {
        image.likes[index] = 1000 + index * 7;
    }
}

static SaveFile reopened(void)
{
    SaveFile file;
    save_file_init(&file, (SaveDevice){read_sector, write_sector, idle, 0}, sectors);
    return file;
}

static void an_empty_file_has_nothing_to_load(void)
{
    SaveFile file = fresh();
    CHECK(!save_file_load(&file, &image));
}

static void stored_state_loads_back_after_a_restart(void)
{
    SaveFile file = fresh();
    save_file_load(&file, &image);
    fill(17, SAVE_MAX_LIKES);
    CHECK(save_file_store(&file, &image));
    CHECK_EQ(writes, SAVE_SLOT_SECTORS);
    CHECK_EQ(writes_outside, 0);
    CHECK(idles >= SAVE_SLOT_SECTORS);
    SaveFile again = reopened();
    memset(&image, 0, sizeof image);
    CHECK(save_file_load(&again, &image));
    CHECK_EQ(image.volume, 17);
    CHECK_EQ(image.repeat, 2);
    CHECK_EQ(image.resume_id, 0xABCD0011u);
    CHECK_EQ(image.resume_ms, 123456);
    CHECK_EQ(image.like_count, SAVE_MAX_LIKES);
    CHECK_EQ(image.likes[SAVE_MAX_LIKES - 1], 1000 + (SAVE_MAX_LIKES - 1) * 7);
}

static void saved_devices_survive_a_restart_next_to_a_full_likes_list(void)
{
    SaveFile file = fresh();
    save_file_load(&file, &image);
    fill(4, SAVE_MAX_LIKES);
    image.bluetooth_on = 1;
    image.device_count = SAVE_MAX_DEVICES;
    for (int device = 0; device < SAVE_MAX_DEVICES; device++) {
        for (int byte = 0; byte < SAVE_ADDRESS_BYTES; byte++) {
            image.devices[device].address[byte] = (uint8_t)(device * 16 + byte);
        }
        memset(image.devices[device].name, 'a' + device, SAVE_NAME_BYTES - 1);
    }
    CHECK(save_file_store(&file, &image));
    SaveFile again = reopened();
    memset(&image, 0, sizeof image);
    CHECK(save_file_load(&again, &image));
    CHECK_EQ(image.bluetooth_on, 1);
    CHECK_EQ(image.device_count, SAVE_MAX_DEVICES);
    CHECK_EQ(image.devices[5].address[5], 85);
    CHECK_EQ(image.devices[3].name[0], 'd');
    CHECK_EQ(image.devices[5].name[SAVE_NAME_BYTES - 1], 0);
    CHECK_EQ(image.like_count, SAVE_MAX_LIKES);
}

static void presets_survive_next_to_a_full_likes_list(void)
{
    SaveFile file = fresh();
    save_file_load(&file, &image);
    fill(9, SAVE_MAX_LIKES);
    for (int slot = 0; slot < SAVE_PRESETS; slot++) {
        memset(image.presets[slot], 0x30 + slot, SAVE_PRESET_BYTES);
    }
    CHECK(save_file_store(&file, &image));
    SaveFile again = reopened();
    memset(&image, 0, sizeof image);
    CHECK(save_file_load(&again, &image));
    CHECK_EQ(image.like_count, SAVE_MAX_LIKES);
    CHECK_EQ(image.likes[SAVE_MAX_LIKES - 1], 1000 + (SAVE_MAX_LIKES - 1) * 7);
    CHECK_EQ(image.presets[0][0], 0x30);
    CHECK_EQ(image.presets[2][SAVE_PRESET_BYTES - 1], 0x32);
}

static void plant_older_file(void)
{
    image.magic = 0x5653464Eu;
    image.version = 1;
    image.sequence = 5;
    uint32_t crc = 0xFFFFFFFFu;
    const uint8_t *bytes = (const uint8_t *)&image;
    for (uint32_t index = 16; index < sizeof image; index++) {
        crc ^= bytes[index];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ ((crc & 1u) != 0 ? 0xEDB88320u : 0);
        }
    }
    image.crc = ~crc;
    for (int index = 0; index < SAVE_SLOT_SECTORS; index++) {
        memcpy(disk[sectors[index]], bytes + index * SAVE_SECTOR_BYTES, SAVE_SECTOR_BYTES);
    }
}

static void a_file_from_before_presets_with_a_full_likes_list_still_loads(void)
{
    SaveFile file = fresh();
    save_file_load(&file, &image);
    fill(6, SAVE_MAX_LIKES);
    image.bluetooth_on = 1;
    image.device_count = 2;
    image.devices[1].address[2] = 77;
    memset(image.presets, 0xFF, sizeof image.presets);
    image.like_count = SAVE_LEGACY_LIKES;
    plant_older_file();
    SaveFile again = reopened();
    memset(&image, 0, sizeof image);
    CHECK(save_file_load(&again, &image));
    CHECK_EQ(image.volume, 6);
    CHECK_EQ(image.like_count, SAVE_MAX_LIKES);
    CHECK_EQ(image.likes[SAVE_MAX_LIKES - 1], 1000 + (SAVE_MAX_LIKES - 1) * 7);
    CHECK_EQ(image.bluetooth_on, 1);
    CHECK_EQ(image.devices[1].address[2], 77);
    for (int slot = 0; slot < SAVE_PRESETS; slot++) {
        CHECK_EQ(image.presets[slot][0], 0);
    }
    CHECK_EQ(image.history_marker, 0);
}

static void a_file_from_before_history_with_more_likes_keeps_its_presets(void)
{
    SaveFile file = fresh();
    save_file_load(&file, &image);
    fill(6, SAVE_MAX_LIKES);
    for (int index = 0; index < SAVE_HISTORY; index++) {
        image.history[index] = 0x48484848u;
    }
    memset(image.presets, 0x31, sizeof image.presets);
    image.like_count = SAVE_MAX_LIKES + SAVE_HISTORY;
    plant_older_file();
    SaveFile again = reopened();
    memset(&image, 0, sizeof image);
    CHECK(save_file_load(&again, &image));
    CHECK_EQ(image.like_count, SAVE_MAX_LIKES);
    CHECK_EQ(image.presets[1][3], 0x31);
    CHECK_EQ(image.history_marker, 0);
}

static void the_newest_of_several_saves_wins(void)
{
    SaveFile file = fresh();
    save_file_load(&file, &image);
    for (uint8_t volume = 1; volume <= 5; volume++) {
        fill(volume, volume);
        CHECK(save_file_store(&file, &image));
    }
    CHECK_EQ(writes_outside, 0);
    SaveFile again = reopened();
    CHECK(save_file_load(&again, &image));
    CHECK_EQ(image.volume, 5);
    CHECK_EQ(image.like_count, 5);
}

static void a_save_cut_short_keeps_the_previous_state(void)
{
    SaveFile file = fresh();
    save_file_load(&file, &image);
    fill(8, 3);
    CHECK(save_file_store(&file, &image));
    fill(9, SAVE_MAX_LIKES);
    fail_write_at = writes + 4;
    CHECK(!save_file_store(&file, &image));
    SaveFile again = reopened();
    CHECK(save_file_load(&again, &image));
    CHECK_EQ(image.volume, 8);
    fill(10, 1);
    CHECK(save_file_store(&again, &image));
    SaveFile third = reopened();
    CHECK(save_file_load(&third, &image));
    CHECK_EQ(image.volume, 10);
}

static void a_write_the_card_garbled_is_reported_and_ignored_on_load(void)
{
    SaveFile file = fresh();
    save_file_load(&file, &image);
    fill(8, 3);
    CHECK(save_file_store(&file, &image));
    fill(9, 4);
    corrupt_write_at = writes + 2;
    CHECK(!save_file_store(&file, &image));
    SaveFile again = reopened();
    CHECK(save_file_load(&again, &image));
    CHECK_EQ(image.volume, 8);
}

static void damage_to_the_newest_copy_falls_back_to_the_older_one(void)
{
    SaveFile file = fresh();
    save_file_load(&file, &image);
    fill(1, 1);
    CHECK(save_file_store(&file, &image));
    fill(2, 2);
    CHECK(save_file_store(&file, &image));
    disk[sectors[SAVE_SLOT_SECTORS + 3]][7] ^= 1;
    SaveFile again = reopened();
    CHECK(save_file_load(&again, &image));
    CHECK_EQ(image.volume, 1);
    disk[sectors[2]][9] ^= 1;
    SaveFile third = reopened();
    CHECK(!save_file_load(&third, &image));
}

static void too_many_likes_or_an_unopened_file_are_refused(void)
{
    SaveFile file = fresh();
    fill(3, 3);
    image.like_count = SAVE_MAX_LIKES + 1;
    CHECK(!save_file_store(&file, &image));
    SaveFile closed = {0};
    fill(3, 3);
    CHECK(!save_file_store(&closed, &image));
    CHECK(!save_file_load(&closed, &image));
    CHECK_EQ(writes, 0);
}

int main(void)
{
    an_empty_file_has_nothing_to_load();
    stored_state_loads_back_after_a_restart();
    saved_devices_survive_a_restart_next_to_a_full_likes_list();
    presets_survive_next_to_a_full_likes_list();
    a_file_from_before_presets_with_a_full_likes_list_still_loads();
    a_file_from_before_history_with_more_likes_keeps_its_presets();
    the_newest_of_several_saves_wins();
    a_save_cut_short_keeps_the_previous_state();
    a_write_the_card_garbled_is_reported_and_ignored_on_load();
    damage_to_the_newest_copy_falls_back_to_the_older_one();
    too_many_likes_or_an_unopened_file_are_refused();
    return check_report();
}

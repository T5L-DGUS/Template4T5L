#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "t5l_stc.h"

#define SCRSAVE_ENTRY_S(min) ((uint16_t)((min) * 5U * 60U))
#define SECTOR_CNT 4
#define SAVEFLASH_CNT 10000
DeviceCtrl G_Device_Ctrl;
static struct { uint16_t showsuccse_time_ms; } G_Queue;
static uint16_t sector_idx;
static uint32_t cur_save_cnt;
static uint8_t vp[0x10000 * 2];
static uint8_t flash[0x13000 * 2];
static unsigned writes, flash_writes;
static unsigned settings_report_requests;

void V851ProtocolRequestSettingsReport(void)
{
    assert(G_Device_Ctrl.Cfg.save_flag == 1);
    ++settings_report_requests;
}

/* Keep native words in the host VP mock: these APIs use C51 uint16_t buffers.
 * Byte-array registers (backlight and language descriptors) are inspected raw. */
void write_dgus_vp(uint32_t addr, const uint8_t *data, uint16_t words)
{ assert(addr + words <= 0x10000); memcpy(vp + addr * 2, data, words * 2); ++writes; }
void read_dgus_vp(uint32_t addr, uint8_t *data, uint16_t words)
{ assert(addr + words <= 0x10000); memcpy(data, vp + addr * 2, words * 2); }
void nor_flash_write(uint32_t addr, uint8_t *data, uint16_t words)
{ assert(addr + words <= 0x13000); memcpy(flash + addr * 2, data, words * 2); ++flash_writes; }
void nor_flash_read(uint32_t addr, uint8_t *data, uint16_t words)
{ assert(addr + words <= 0x13000); memcpy(data, flash + addr * 2, words * 2); }
void SwitchPageById(uint8_t page) { (void)page; }
void ClosePopupPage(void)
{ const uint8_t zero[2] = {0, 0}; write_dgus_vp(0xE8, zero, 1); }
#include "settings_impl.h"

static uint16_t word(uint16_t addr)
{ uint16_t value; memcpy(&value, vp + addr * 2, sizeof(value)); return value; }

static void test_display(void)
{
    SYS_CONFIG previous;
    unsigned before;
    Dev_Init();
    G_Device_Ctrl.Cfg.off_display_flag = 0x12;
    Set_Sys_Display(19, 10, 2);
    assert(G_Device_Ctrl.Cfg.ligth_value == 19);
    assert(G_Device_Ctrl.Cfg.off_display_time_min == 2);
    assert(G_Device_Ctrl.Cfg.off_display_time_s == 600);
    assert(G_Device_Ctrl.Cfg.off_display_flag == 2 && G_Device_Ctrl.Cfg.screen_mode == 2);
    assert(word(SCREEN_MIN_VP) == 2 && word(SCREEN_SAVESTA_VP) == 2);
    assert(word(LIGHT_ADD_SUB_VP) == 19 && word(LIGHT_NEEDLE_VP) == 0);
    assert(vp[0x82 * 2] == 19 && vp[0x82 * 2 + 1] == 19 && word(0xE8) == 0);
    assert(G_Device_Ctrl.Cfg.save_flag == 1 && G_Device_Ctrl.Cfg.save_interval_times == 2);
    Set_Sys_Display(100, 15, 3);
    assert(G_Device_Ctrl.Cfg.off_display_time_s == 0 && G_Device_Ctrl.Cfg.off_display_flag == 3);
    assert(word(LIGHT_NEEDLE_VP) == 360);
    Set_Sys_Display(0, 5, 1);
    assert(G_Device_Ctrl.Cfg.off_display_time_s == 300 && G_Device_Ctrl.Cfg.off_display_flag == 1);
    assert(G_Device_Ctrl.Cfg.ligth_value == 0 && word(LIGHT_NEEDLE_VP) == 0);
    assert(vp[0x82 * 2] == 0 && vp[0x82 * 2 + 1] == 0);
    Set_Screen_Param(21); assert(word(LIGHT_NEEDLE_VP) == 4);
    previous = G_Device_Ctrl.Cfg; before = writes;
    Set_Sys_Display(101, 5, 1);
    Set_Sys_Display(20, 0, 1); Set_Sys_Display(20, 6, 1); Set_Sys_Display(20, 20, 1);
    Set_Sys_Display(20, 5, 0); Set_Sys_Display(20, 5, 4);
    Set_Screen_Param(101); Set_Screen_Param(65535);
    assert(writes == before && memcmp(&previous, &G_Device_Ctrl.Cfg, sizeof(previous)) == 0);
}

static void test_settings(void)
{
    uint8_t language;
    unsigned before;
    Dev_Init();
    G_Device_Ctrl.environment.temperature = 25;
    Set_Sys_Temperature_Unit(2);
    assert(G_Device_Ctrl.Cfg.temp_uint == 2 && word(0x5126) == 2 && word(0x5311) == 77);
    Set_Sys_Temperature_Unit(1);
    assert(G_Device_Ctrl.Cfg.temp_uint == 1 && word(0x5126) == 1 && word(0x5311) == 25);
    before = writes;
    Set_Sys_Temperature_Unit(0); Set_Sys_Temperature_Unit(3);
    assert(writes == before && G_Device_Ctrl.Cfg.temp_uint == 1);
    Set_Sys_Volume(37);
    assert(G_Device_Ctrl.Cfg.volume == 37 && word(VOLUME_ADD_SUB_VP) == 37 && word(VOLUME_NEEDLE_VP) == 133);
    Set_Sys_Volume(0); assert(word(VOLUME_NEEDLE_VP) == 0);
    Set_Sys_Volume(100); assert(word(VOLUME_NEEDLE_VP) == 360);
    before = writes; Set_Sys_Volume(101);
    assert(writes == before && G_Device_Ctrl.Cfg.volume == 100);
    for(language = 1; language <= 4; ++language)
    {
        Set_Sys_Language(language);
        assert(G_Device_Ctrl.Cfg.language == language && word(0x535B) == language);
        assert(vp[0x5400 * 2] == 55 + (language - 1) * 5);
    }
    before = writes; Set_Sys_Language(0); Set_Sys_Language(5);
    assert(writes == before && G_Device_Ctrl.Cfg.language == 4);
    Set_Sys_Display(19, 10, 2);
    Set_Sys_Local_Password_Enabled(0);
    Updata_Vpdata_To_Report();
    assert(word(0x3000) == 1 && word(0x3001) == 19 && word(0x3002) == 2);
    assert(word(0x3003) == 2 && word(0x3004) == 100 && word(0x3005) == 4);
    assert(word(0x3006) == 0);
    Set_Sys_Local_Password_Enabled(1); Updata_Vpdata_To_Report(); assert(word(0x3006) == 1);
}

static void test_password(void)
{
    uint8_t old[] = "1234", wrong[] = "5678", changed[] = "9012", invalid[] = "1x34";
    unsigned before;
    Dev_Init();
    memcpy(G_Device_Ctrl.Cfg.passwd, old, 4);
    assert(G_Device_Ctrl.Cfg.local_password_enabled == 1);
    assert(compare_passwd(old) && !compare_passwd(wrong) && !compare_passwd(invalid));
    Set_Sys_Local_Password_Enabled(0);
    assert(G_Device_Ctrl.Cfg.local_password_enabled == 0 && G_Device_Ctrl.Cfg.save_flag == 1);
    before = writes;
    assert(compare_passwd(wrong) && compare_passwd(invalid));
    assert(writes == before);
    assert(Set_Sys_Password(wrong, changed, changed) == 1);
    assert(memcmp(G_Device_Ctrl.Cfg.passwd, old, 4) == 0);
    assert(Set_Sys_Password(old, changed, changed) == 0);
    Set_Sys_Local_Password_Enabled(1);
    assert(!compare_passwd(old) && compare_passwd(changed));
    G_Device_Ctrl.Cfg.save_flag = 0;
    Set_Sys_Local_Password_Enabled(2); Set_Sys_Local_Password_Enabled(255);
    assert(G_Device_Ctrl.Cfg.local_password_enabled == 1 && G_Device_Ctrl.Cfg.save_flag == 0);
}

static void test_password_report(void)
{
    uint8_t old[] = "1234", wrong[] = "5678", changed[] = "9012", invalid[] = "1x34";
    uint8_t enabled;
    unsigned before;
    SYS_CONFIG saved;

    for(enabled = 0; enabled <= 1; ++enabled)
    {
        Dev_Init();
        memcpy(G_Device_Ctrl.Cfg.passwd, old, 4);
        Set_Sys_Local_Password_Enabled(enabled);
        G_Device_Ctrl.Cfg.save_flag = 0;
        before = settings_report_requests;
        saved = G_Device_Ctrl.Cfg;

        /* Disabling operation-password checks must not bypass password changes. */
        assert(Set_Sys_Password(wrong, changed, changed) == 1);
        assert(Set_Sys_Password(invalid, changed, changed) == 2);
        assert(Set_Sys_Password(old, invalid, invalid) == 2);
        assert(Set_Sys_Password(old, changed, invalid) == 2);
        assert(Set_Sys_Password(old, changed, wrong) == 2);
        assert(Set_Sys_Password(NULL, changed, changed) == 2);
        assert(Set_Sys_Password(old, NULL, changed) == 2);
        assert(Set_Sys_Password(old, changed, NULL) == 2);
        assert(settings_report_requests == before);
        assert(memcmp(&saved, &G_Device_Ctrl.Cfg, sizeof(saved)) == 0);

        assert(Set_Sys_Password(old, changed, changed) == 0);
        assert(settings_report_requests == before + 1);
        assert(G_Device_Ctrl.Cfg.save_flag == 1);
        assert(G_Device_Ctrl.Cfg.local_password_enabled == enabled);
        assert(memcmp(G_Device_Ctrl.Cfg.passwd, changed, 4) == 0);

        /* Each subsequent successful confirmation requests another report. */
        G_Device_Ctrl.Cfg.save_flag = 0;
        assert(Set_Sys_Password(changed, wrong, wrong) == 0);
        assert(settings_report_requests == before + 2);
        assert(G_Device_Ctrl.Cfg.local_password_enabled == enabled);
        assert(memcmp(G_Device_Ctrl.Cfg.passwd, wrong, 4) == 0);
        G_Device_Ctrl.Cfg.save_flag = 0;
        assert(Set_Sys_Password(wrong, wrong, wrong) == 0);
        assert(settings_report_requests == before + 3);
        assert(G_Device_Ctrl.Cfg.local_password_enabled == enabled);
    }
}

static uint16_t stored_password_flag(void)
{
    uint16_t value;
    memcpy(&value, flash + (MAIN_DATA_ADDR + sector_idx * 0x800 + 23) * 2, 2);
    return value;
}

static void patch_password_flag(uint16_t value)
{
    uint8_t *record = flash + (MAIN_DATA_ADDR + sector_idx * 0x800) * 2;
    memcpy(record + 23 * 2, &value, 2);
    Calculate_CRC16_Flash(record, DATALEN - 2, 1);
    memcpy(flash + (BACK_DATA_ADDR + sector_idx * 0x800) * 2, record, DATALEN);
}

static void test_flash(void)
{
    unsigned before;
    uint16_t legacy[] = {0, 1, 0xFFFF, 0xA502, 0xB500};
    unsigned i;
    memset(flash, 0xFF, sizeof(flash));
    Dev_Init(); Flash_DataInit();
    assert(G_Device_Ctrl.Cfg.local_password_enabled == 1 && stored_password_flag() == 0xA501);
    assert(memcmp(G_Device_Ctrl.Cfg.passwd, PASSWD, 4) == 0);
    Set_Sys_Local_Password_Enabled(0);
    before = flash_writes;
    Flash_SaveData(); assert(flash_writes == before);
    G_Device_Ctrl.Cfg.save_interval_times = 0;
    Flash_SaveData();
    assert(flash_writes == before + 2 && stored_password_flag() == 0xA500);
    Dev_Init(); Flash_DataInit(); assert(G_Device_Ctrl.Cfg.local_password_enabled == 0);
    Set_Sys_Local_Password_Enabled(1); G_Device_Ctrl.Cfg.save_interval_times = 0; Flash_SaveData();
    assert(stored_password_flag() == 0xA501);
    Dev_Init(); Flash_DataInit(); assert(G_Device_Ctrl.Cfg.local_password_enabled == 1);
    for(i = 0; i < sizeof(legacy) / sizeof(legacy[0]); ++i)
    {
        patch_password_flag(legacy[i]);
        G_Device_Ctrl.Cfg.local_password_enabled = 0;
        Flash_DataInit();
        assert(G_Device_Ctrl.Cfg.local_password_enabled == 1);
    }
    /* CRC failure of the primary record restores the explicit off marker from backup. */
    patch_password_flag(0xA500);
    flash[(MAIN_DATA_ADDR + sector_idx * 0x800) * 2] ^= 1;
    Dev_Init(); Flash_DataInit();
    assert(G_Device_Ctrl.Cfg.local_password_enabled == 0 && stored_password_flag() == 0xA500);
    Updata_Vpdata_To_Report(); assert(word(0x3006) == 0);
}

static void patch_settings(const uint16_t values[6])
{
    static const uint8_t indices[] = {9, 10, 11, 12, 13, 18};
    uint8_t *record = flash + (MAIN_DATA_ADDR + sector_idx * 0x800) * 2;
    unsigned i;
    for(i = 0; i < 6; ++i) memcpy(record + indices[i] * 2, &values[i], 2);
    Calculate_CRC16_Flash(record, DATALEN - 2, 1);
    assert(Calculate_CRC16_Flash(record, DATALEN, 0) == 0);
    memcpy(flash + (BACK_DATA_ADDR + sector_idx * 0x800) * 2, record, DATALEN);
}

static void expect_settings(const uint16_t values[6])
{
    unsigned i;
    assert(G_Device_Ctrl.Cfg.temp_uint == values[0]);
    assert(G_Device_Ctrl.Cfg.ligth_value == values[1]);
    assert(G_Device_Ctrl.Cfg.screen_mode == values[2]);
    assert(G_Device_Ctrl.Cfg.off_display_time_min == values[3]);
    assert(G_Device_Ctrl.Cfg.volume == values[4]);
    assert(G_Device_Ctrl.Cfg.language == values[5]);
    assert(word(0x5126) == values[0] && word(SCREEN_SAVESTA_VP) == values[2]);
    assert(word(SCREEN_MIN_VP) == values[3] && word(VOLUME_ADD_SUB_VP) == values[4]);
    assert(word(0x535B) == values[5]);
    Updata_Vpdata_To_Report();
    for(i = 0; i < 6; ++i)
    {
        unsigned source = (i == 2) ? 3 : ((i == 3) ? 2 : i);
        assert(word((uint16_t)(0x3000 + i)) == values[source]);
    }
    assert(word(0x3006) == 1);
}

static void test_flash_invalid_settings(void)
{
    static const uint16_t defaults[] = {1, 80, 1, 1, 50, 1};
    static const uint16_t invalid[][6] = {
        {0, 101, 0, 0, 101, 0},
        {3, 256, 4, 4, 256, 5},
        {0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF}
    };
    unsigned i;
    memset(flash, 0xFF, sizeof(flash));
    Dev_Init(); Flash_DataInit();
    for(i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i)
    {
        patch_settings(invalid[i]);
        Dev_Init(); Flash_DataInit();
        expect_settings(defaults);
        /* A normal save repairs the retained valid-CRC legacy record too. */
        Start_Once_SaveData(); G_Device_Ctrl.Cfg.save_interval_times = 0;
        Flash_SaveData(); Dev_Init(); Flash_DataInit();
        expect_settings(defaults);
    }
    {
        const uint16_t mixed[] = {2, 0, 3, 3, 0, 0};
        const uint16_t expected[] = {2, 0, 3, 3, 0, 1};
        patch_settings(mixed);
        Dev_Init(); Flash_DataInit();
        expect_settings(expected);
    }
}

static void test_flash_valid_settings(void)
{
    static const uint16_t boundaries[][6] = {
        {1, 0, 3, 1, 0, 1},
        {2, 100, 2, 3, 100, 4},
        {1, 19, 1, 2, 37, 2},
        {2, 20, 3, 3, 50, 3}
    };
    unsigned i;
    memset(flash, 0xFF, sizeof(flash));
    Dev_Init(); Flash_DataInit();
    for(i = 0; i < sizeof(boundaries) / sizeof(boundaries[0]); ++i)
    {
        patch_settings(boundaries[i]);
        Dev_Init(); Flash_DataInit();
        expect_settings(boundaries[i]);
    }
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if(strcmp(argv[1], "display") == 0) test_display();
    else if(strcmp(argv[1], "settings") == 0) test_settings();
    else if(strcmp(argv[1], "password") == 0) test_password();
    else if(strcmp(argv[1], "password-report") == 0) test_password_report();
    else if(strcmp(argv[1], "flash") == 0) test_flash();
    else if(strcmp(argv[1], "flash-invalid-settings") == 0) test_flash_invalid_settings();
    else if(strcmp(argv[1], "flash-valid-settings") == 0) test_flash_valid_settings();
    else assert(0);
    puts("settings API tests passed");
    return 0;
}

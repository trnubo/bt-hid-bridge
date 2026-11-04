#include "core/bt_report.h"
#include "unity.h"

void setUp(void) {
}

void tearDown(void) {
}

static void test_boot_report(void) {
    const uint8_t pkt[] = {0xA1, 0x02, 0x00, 0x04, 0x05, 0, 0, 0, 0};
    bt_boot_kbd_t kb;
    TEST_ASSERT_TRUE(bt_boot_kbd_parse(pkt, sizeof pkt, false, &kb));
    TEST_ASSERT_EQUAL_HEX8(0x02, kb.mods);
    const uint8_t keys[] = {0x04, 0x05, 0, 0, 0, 0};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(keys, kb.keys, 6);
    TEST_ASSERT_FALSE(kb.had_report_id);
}

static void test_stray_report_id(void) {
    const uint8_t pkt[] = {0xA1, 0x01, 0x20, 0x00, 0x1E, 0, 0, 0, 0, 0};
    bt_boot_kbd_t kb;
    TEST_ASSERT_TRUE(bt_boot_kbd_parse(pkt, sizeof pkt, false, &kb));
    TEST_ASSERT_EQUAL_HEX8(0x20, kb.mods);
    TEST_ASSERT_EQUAL_HEX8(0x1E, kb.keys[0]);
    TEST_ASSERT_TRUE(kb.had_report_id);
}

static void test_longer_report_truncated(void) {
    const uint8_t pkt[] = {0xA1, 0x00, 0x00, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    bt_boot_kbd_t kb;
    TEST_ASSERT_TRUE(bt_boot_kbd_parse(pkt, sizeof pkt, false, &kb));
    TEST_ASSERT_EQUAL_HEX8(6, kb.keys[5]);
}

static void test_rejects(void) {
    bt_boot_kbd_t kb;
    const uint8_t not_input[] = {0xA2, 0, 0, 4, 0, 0, 0, 0, 0};
    const uint8_t mouse[] = {0xA1, 0x01, 0x05, 0xFB};       // boot mouse
    const uint8_t short_kb[] = {0xA1, 0x02, 0x00, 0x04, 0, 0, 0}; // 7 bytes
    TEST_ASSERT_FALSE(bt_boot_kbd_parse(not_input, sizeof not_input, false, &kb));
    TEST_ASSERT_FALSE(bt_boot_kbd_parse(mouse, sizeof mouse, false, &kb));
    TEST_ASSERT_FALSE(bt_boot_kbd_parse(short_kb, sizeof short_kb, false, &kb));
    TEST_ASSERT_FALSE(bt_boot_kbd_parse(not_input, 0, false, &kb));
    TEST_ASSERT_FALSE(bt_boot_kbd_parse(mouse, 1, false, &kb));
}

// Keychron K10 Pro, seen on hardware: report-protocol framing despite
// SET_PROTOCOL(boot), plus an ID 0x0B report that must not read as mods 0x0B.
static void test_report_id_framing_k10_pro(void) {
    const uint8_t key[] = {0xA1, 0x01, 0x00, 0x00, 0x51, 0, 0, 0, 0, 0};
    const uint8_t other[] = {0xA1, 0x0B, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    bt_boot_kbd_t kb;
    TEST_ASSERT_TRUE(bt_boot_kbd_parse(key, sizeof key, false, &kb)); // first report
    TEST_ASSERT_TRUE(kb.had_report_id);
    TEST_ASSERT_EQUAL_HEX8(0x51, kb.keys[0]);
    TEST_ASSERT_FALSE(bt_boot_kbd_parse(other, sizeof other, true, &kb));
    TEST_ASSERT_TRUE(bt_boot_kbd_parse(key, sizeof key, true, &kb));
    TEST_ASSERT_EQUAL_HEX8(0x51, kb.keys[0]);
}

static void test_expect_id_rejects_plain_boot_reports(void) {
    const uint8_t boot[] = {0xA1, 0x02, 0x00, 0x04, 0, 0, 0, 0, 0};
    const uint8_t id1_longer[] = {0xA1, 0x01, 0x02, 0x00, 0x04, 0, 0, 0, 0, 0, 0xEE};
    bt_boot_kbd_t kb;
    TEST_ASSERT_FALSE(bt_boot_kbd_parse(boot, sizeof boot, true, &kb));
    TEST_ASSERT_TRUE(bt_boot_kbd_parse(id1_longer, sizeof id1_longer, true, &kb));
    TEST_ASSERT_EQUAL_HEX8(0x02, kb.mods);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_boot_report);
    RUN_TEST(test_stray_report_id);
    RUN_TEST(test_longer_report_truncated);
    RUN_TEST(test_rejects);
    RUN_TEST(test_report_id_framing_k10_pro);
    RUN_TEST(test_expect_id_rejects_plain_boot_reports);
    return UNITY_END();
}

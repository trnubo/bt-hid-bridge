// What a bond's pairing achieved and encryption changes (core/link_sec.h;
// SECURITY.md SEC-16, SEC-19; audit G9, G10, G22).
#include "core/link_sec.h"
#include "unity.h"

void setUp(void) {
}

void tearDown(void) {
}

static void test_classic_key_types(void) {
    TEST_ASSERT_EQUAL_HEX8(LINK_SEC_KNOWN | LINK_SEC_LEGACY, link_sec_from_key_type(LINK_KEY_COMBINATION));
    TEST_ASSERT_EQUAL_HEX8(LINK_SEC_KNOWN | LINK_SEC_LEGACY, link_sec_from_key_type(LINK_KEY_LOCAL_UNIT));
    TEST_ASSERT_EQUAL_HEX8(LINK_SEC_KNOWN, link_sec_from_key_type(LINK_KEY_UNAUTH_P192));
    TEST_ASSERT_EQUAL_HEX8(LINK_SEC_KNOWN | LINK_SEC_AUTHENTICATED,
                           link_sec_from_key_type(LINK_KEY_AUTH_P192));
    TEST_ASSERT_EQUAL_HEX8(LINK_SEC_KNOWN | LINK_SEC_SC, link_sec_from_key_type(LINK_KEY_UNAUTH_P256));
    TEST_ASSERT_EQUAL_HEX8(LINK_SEC_KNOWN | LINK_SEC_SC | LINK_SEC_AUTHENTICATED,
                           link_sec_from_key_type(LINK_KEY_AUTH_P256));
    TEST_ASSERT_EQUAL_HEX8(0, link_sec_from_key_type(LINK_KEY_DEBUG));
    TEST_ASSERT_EQUAL_HEX8(0, link_sec_from_key_type(LINK_KEY_CHANGED));
    TEST_ASSERT_EQUAL_HEX8(0, link_sec_from_key_type(0xFF));
}

static void test_le(void) {
    TEST_ASSERT_EQUAL_HEX8(LINK_SEC_KNOWN, link_sec_from_le(false, false));
    TEST_ASSERT_EQUAL_HEX8(LINK_SEC_KNOWN | LINK_SEC_SC, link_sec_from_le(false, true));
    TEST_ASSERT_EQUAL_HEX8(LINK_SEC_KNOWN | LINK_SEC_SC | LINK_SEC_AUTHENTICATED, link_sec_from_le(true, true));
}

static void test_weak(void) {
    TEST_ASSERT_FALSE(link_sec_weak(0)); // unknown: no claim either way
    TEST_ASSERT_TRUE(link_sec_weak(link_sec_from_key_type(LINK_KEY_UNAUTH_P256))); // Just Works
    TEST_ASSERT_TRUE(link_sec_weak(link_sec_from_key_type(LINK_KEY_COMBINATION))); // legacy PIN
    TEST_ASSERT_FALSE(link_sec_weak(link_sec_from_key_type(LINK_KEY_AUTH_P256)));
    TEST_ASSERT_FALSE(link_sec_weak(link_sec_from_key_type(LINK_KEY_AUTH_P192)));
    TEST_ASSERT_TRUE(link_sec_weak(LINK_SEC_KNOWN | LINK_SEC_AUTHENTICATED | LINK_SEC_LEGACY));
}

static void test_encryption_change(void) {
    TEST_ASSERT_EQUAL(LINK_ENC_OFF, link_sec_encryption_change(0, false));
    TEST_ASSERT_EQUAL(LINK_ENC_OFF, link_sec_encryption_change(0, true));
    TEST_ASSERT_EQUAL(LINK_ENC_OK, link_sec_encryption_change(1, false)); // E0, legacy bond
    TEST_ASSERT_EQUAL(LINK_ENC_OK, link_sec_encryption_change(2, false));
    TEST_ASSERT_EQUAL(LINK_ENC_OK, link_sec_encryption_change(2, true));  // AES-CCM, SC bond
    TEST_ASSERT_EQUAL(LINK_ENC_DOWNGRADE, link_sec_encryption_change(1, true)); // BIAS/BLUFFS
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_classic_key_types);
    RUN_TEST(test_le);
    RUN_TEST(test_weak);
    RUN_TEST(test_encryption_change);
    return UNITY_END();
}

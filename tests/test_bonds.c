#include <string.h>

#include "core/bonds.h"
#include "unity.h"

static bonds_t b;
static const uint8_t A[6] = {0xDC, 0x2C, 0x26, 0xA1, 0xB2, 0xC3};
static const uint8_t B[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};

void setUp(void) {
    bonds_init(&b);
}

void tearDown(void) {
}

static void addr_n(uint8_t out[6], uint8_t n) {
    memset(out, 0, 6);
    out[5] = n;
}

static void test_upsert_find_remove(void) {
    bonds_upsert(&b, A, BT_ATYPE_CLASSIC, 0x2540, "Keychron K2");
    bonds_upsert(&b, B, BT_ATYPE_CLASSIC, 0, NULL);
    TEST_ASSERT_EQUAL_UINT8(2, b.count);
    const bond_t *e = bonds_find(&b, A);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL_STRING("Keychron K2", e->name);
    TEST_ASSERT_EQUAL_HEX32(0x2540, e->cod);
    TEST_ASSERT_TRUE(bonds_remove(&b, A));
    TEST_ASSERT_FALSE(bonds_remove(&b, A));
    TEST_ASSERT_NULL(bonds_find(&b, A));
    TEST_ASSERT_NOT_NULL(bonds_find(&b, B));
}

static void test_upsert_keeps_known_name_and_cod(void) {
    bonds_upsert(&b, A, BT_ATYPE_CLASSIC, 0x2540, "Keychron K2");
    bonds_upsert(&b, A, BT_ATYPE_CLASSIC, 0, NULL); // reconnect: nothing new known
    TEST_ASSERT_EQUAL_UINT8(1, b.count);
    TEST_ASSERT_EQUAL_STRING("Keychron K2", bonds_find(&b, A)->name);
    TEST_ASSERT_EQUAL_HEX32(0x2540, bonds_find(&b, A)->cod);
    bonds_upsert(&b, A, BT_ATYPE_CLASSIC, 0x5C0, "Renamed");
    TEST_ASSERT_EQUAL_STRING("Renamed", bonds_find(&b, A)->name);
}

static void test_name_truncated(void) {
    bonds_upsert(&b, A, BT_ATYPE_CLASSIC, 0, "0123456789012345678901234567890");
    TEST_ASSERT_EQUAL_size_t(BOND_NAME_MAX, strlen(bonds_find(&b, A)->name));
}

static void test_full_replaces_oldest(void) {
    uint8_t a[6];
    for (uint8_t i = 0; i < BONDS_MAX; i++) {
        addr_n(a, i);
        bonds_upsert(&b, a, BT_ATYPE_CLASSIC, 0, NULL);
    }
    addr_n(a, 100);
    bonds_upsert(&b, a, BT_ATYPE_CLASSIC, 0, NULL);
    TEST_ASSERT_EQUAL_UINT8(BONDS_MAX, b.count);
    addr_n(a, 0);
    TEST_ASSERT_NULL(bonds_find(&b, a));
    addr_n(a, 100);
    TEST_ASSERT_NOT_NULL(bonds_find(&b, a));
}

static void test_serialize_roundtrip(void) {
    bonds_upsert(&b, A, BT_ATYPE_CLASSIC, 0x2540, "Keychron K2");
    bonds_upsert(&b, B, BT_ATYPE_CLASSIC, 0x580, "");
    uint8_t blob[BONDS_BLOB_MAX];
    size_t n = bonds_serialize(&b, blob, sizeof blob);
    TEST_ASSERT_GREATER_THAN_size_t(0, n);
    bonds_t back;
    TEST_ASSERT_TRUE(bonds_deserialize(&back, blob, n));
    TEST_ASSERT_EQUAL_UINT8(2, back.count);
    TEST_ASSERT_EQUAL_MEMORY(&b.entry[0], &back.entry[0], sizeof b.entry[0]);
    TEST_ASSERT_EQUAL_MEMORY(&b.entry[1], &back.entry[1], sizeof b.entry[1]);
}

static void test_serialize_full_table_fits(void) {
    uint8_t a[6];
    char name[BOND_NAME_MAX + 1];
    memset(name, 'x', BOND_NAME_MAX);
    name[BOND_NAME_MAX] = '\0';
    for (uint8_t i = 0; i < BONDS_MAX; i++) {
        addr_n(a, i);
        bonds_upsert(&b, a, BT_ATYPE_CLASSIC, 0xFFFFFF, name);
    }
    uint8_t blob[BONDS_BLOB_MAX];
    TEST_ASSERT_EQUAL_size_t(BONDS_BLOB_MAX, bonds_serialize(&b, blob, sizeof blob));
}

static void test_embedded_nul_in_stored_name_is_cut(void) {
    // Found by fuzz_bt: [ver][count][addr][cod][len 5]["?\xf8\0\xf8\0"]
    const uint8_t blob[] = {1, 1, 0, 0, 0, 0, 0, 0xFF, 0xFD, 0x04, 0x01, 5, // v1
                            0x3F, 0xF8, 0x00, 0xF8, 0x00};
    TEST_ASSERT_TRUE(bonds_deserialize(&b, blob, sizeof blob));
    TEST_ASSERT_EQUAL_STRING("?\xf8", b.entry[0].name);
    uint8_t out[BONDS_BLOB_MAX];
    size_t n = bonds_serialize(&b, out, sizeof out);
    bonds_t back;
    TEST_ASSERT_TRUE(bonds_deserialize(&back, out, n));
    TEST_ASSERT_EQUAL_MEMORY(&b, &back, sizeof b);
}

// SECURITY.md SEC-29: a name can't carry terminal control sequences.
static void test_name_control_characters_removed(void) {
    bonds_upsert(&b, A, BT_ATYPE_CLASSIC, 0x540, "Evil\x1b[2J\x07Kbd\x7f\t\xc2\x9b" "31m");
    TEST_ASSERT_EQUAL_STRING("Evil[2JKbd31m", bonds_find(&b, A)->name);
    // Other UTF-8 is kept, including U+00A0..U+00FF (C2 A0.., C3 ..).
    bonds_upsert(&b, A, BT_ATYPE_CLASSIC, 0, "variley\xe2\x80\x99s \xc2\xa0Magic\xc3\xa9");
    TEST_ASSERT_EQUAL_STRING("variley\xe2\x80\x99s \xc2\xa0Magic\xc3\xa9", bonds_find(&b, A)->name);
    char out[8];
    TEST_ASSERT_EQUAL_size_t(7, bt_name_clean(out, sizeof out, "\x1b" "abcdefghij", 11));
    TEST_ASSERT_EQUAL_STRING("abcdefg", out);
    TEST_ASSERT_EQUAL_size_t(1, bt_name_clean(out, sizeof out, "\xc2", 1)); // a lone lead byte: not a control
}

static void test_deserialize_rejects_bad_blobs(void) {
    bonds_upsert(&b, A, BT_ATYPE_CLASSIC, 0x2540, "K2");
    uint8_t blob[BONDS_BLOB_MAX];
    size_t n = bonds_serialize(&b, blob, sizeof blob);
    bonds_t back;
    TEST_ASSERT_FALSE(bonds_deserialize(&back, blob, n - 1)); // truncated name
    TEST_ASSERT_EQUAL_UINT8(0, back.count);
    blob[0] = 9; // version
    TEST_ASSERT_FALSE(bonds_deserialize(&back, blob, n));
    blob[0] = 2;
    blob[1] = BONDS_MAX + 1; // count
    TEST_ASSERT_FALSE(bonds_deserialize(&back, blob, n));
    blob[1] = 1;
    blob[2 + 6] = BT_ATYPE_COUNT; // address type
    TEST_ASSERT_FALSE(bonds_deserialize(&back, blob, n));
    blob[2 + 6] = BT_ATYPE_LE_RANDOM;
    blob[2 + 10] = BOND_NAME_MAX + 1; // name length
    TEST_ASSERT_FALSE(bonds_deserialize(&back, blob, sizeof blob));
    TEST_ASSERT_FALSE(bonds_deserialize(&back, blob, 1));
}

// M3 firmware wrote v1 blobs (no address type): read them as Classic.
static void test_v1_blob_migrates_as_classic(void) {
    const uint8_t v1[] = {1, 1, 0x6C, 0x93, 0x08, 0x68, 0xD2, 0x81, 0x40, 0x25, 0x00, 3, 'K', '1', '0'};
    TEST_ASSERT_TRUE(bonds_deserialize(&b, v1, sizeof v1));
    TEST_ASSERT_EQUAL_UINT8(1, b.count);
    TEST_ASSERT_EQUAL_UINT8(BT_ATYPE_CLASSIC, b.entry[0].atype);
    TEST_ASSERT_EQUAL_HEX32(0x2540, b.entry[0].cod);
    TEST_ASSERT_EQUAL_STRING("K10", b.entry[0].name);
    uint8_t out[BONDS_BLOB_MAX];
    size_t n = bonds_serialize(&b, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT8(2, out[0]); // written back as v2
    bonds_t back;
    TEST_ASSERT_TRUE(bonds_deserialize(&back, out, n));
    TEST_ASSERT_EQUAL_MEMORY(&b, &back, sizeof b);
}

static void test_le_entry_roundtrip_and_victim(void) {
    bonds_upsert(&b, A, BT_ATYPE_LE_RANDOM, 0x03C1, "MX Keys");
    TEST_ASSERT_EQUAL_UINT8(BT_ATYPE_LE_RANDOM, bonds_find(&b, A)->atype);
    TEST_ASSERT_TRUE(bt_atype_is_le(bonds_find(&b, A)->atype));
    TEST_ASSERT_NULL(bonds_victim(&b, B)); // not full
    uint8_t a[6];
    for (uint8_t i = 1; i < BONDS_MAX; i++) {
        addr_n(a, i);
        bonds_upsert(&b, a, BT_ATYPE_CLASSIC, 0, NULL);
    }
    TEST_ASSERT_NULL(bonds_victim(&b, A)); // already known: updated in place
    TEST_ASSERT_EQUAL_PTR(&b.entry[0], bonds_victim(&b, B));
    TEST_ASSERT_EQUAL_MEMORY(A, bonds_victim(&b, B)->addr, 6);
}

static void test_duplicate_address_in_blob_rejected(void) {
    bonds_upsert(&b, A, BT_ATYPE_CLASSIC, 0, "x");
    uint8_t blob[64];
    size_t n = bonds_serialize(&b, blob, sizeof blob);
    memcpy(blob + n, blob + 2, n - 2);
    blob[1] = 2;
    bonds_t back;
    TEST_ASSERT_FALSE(bonds_deserialize(&back, blob, 2 * n - 2));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_upsert_find_remove);
    RUN_TEST(test_upsert_keeps_known_name_and_cod);
    RUN_TEST(test_name_truncated);
    RUN_TEST(test_full_replaces_oldest);
    RUN_TEST(test_serialize_roundtrip);
    RUN_TEST(test_serialize_full_table_fits);
    RUN_TEST(test_embedded_nul_in_stored_name_is_cut);
    RUN_TEST(test_name_control_characters_removed);
    RUN_TEST(test_deserialize_rejects_bad_blobs);
    RUN_TEST(test_v1_blob_migrates_as_classic);
    RUN_TEST(test_le_entry_roundtrip_and_victim);
    RUN_TEST(test_duplicate_address_in_blob_rejected);
    return UNITY_END();
}

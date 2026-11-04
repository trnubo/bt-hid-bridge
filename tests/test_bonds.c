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
    bonds_upsert(&b, A, 0x2540, "Keychron K2");
    bonds_upsert(&b, B, 0, NULL);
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
    bonds_upsert(&b, A, 0x2540, "Keychron K2");
    bonds_upsert(&b, A, 0, NULL); // reconnect: nothing new known
    TEST_ASSERT_EQUAL_UINT8(1, b.count);
    TEST_ASSERT_EQUAL_STRING("Keychron K2", bonds_find(&b, A)->name);
    TEST_ASSERT_EQUAL_HEX32(0x2540, bonds_find(&b, A)->cod);
    bonds_upsert(&b, A, 0x5C0, "Renamed");
    TEST_ASSERT_EQUAL_STRING("Renamed", bonds_find(&b, A)->name);
}

static void test_name_truncated(void) {
    bonds_upsert(&b, A, 0, "0123456789012345678901234567890");
    TEST_ASSERT_EQUAL_size_t(BOND_NAME_MAX, strlen(bonds_find(&b, A)->name));
}

static void test_full_replaces_oldest(void) {
    uint8_t a[6];
    for (uint8_t i = 0; i < BONDS_MAX; i++) {
        addr_n(a, i);
        bonds_upsert(&b, a, 0, NULL);
    }
    addr_n(a, 100);
    bonds_upsert(&b, a, 0, NULL);
    TEST_ASSERT_EQUAL_UINT8(BONDS_MAX, b.count);
    addr_n(a, 0);
    TEST_ASSERT_NULL(bonds_find(&b, a));
    addr_n(a, 100);
    TEST_ASSERT_NOT_NULL(bonds_find(&b, a));
}

static void test_serialize_roundtrip(void) {
    bonds_upsert(&b, A, 0x2540, "Keychron K2");
    bonds_upsert(&b, B, 0x580, "");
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
        bonds_upsert(&b, a, 0xFFFFFF, name);
    }
    uint8_t blob[BONDS_BLOB_MAX];
    TEST_ASSERT_EQUAL_size_t(BONDS_BLOB_MAX, bonds_serialize(&b, blob, sizeof blob));
}

static void test_embedded_nul_in_stored_name_is_cut(void) {
    // Found by fuzz_bt: [ver][count][addr][cod][len 5]["?\xf8\0\xf8\0"]
    const uint8_t blob[] = {1, 1, 0, 0, 0, 0, 0, 0xFF, 0xFD, 0x04, 0x01, 5,
                            0x3F, 0xF8, 0x00, 0xF8, 0x00};
    TEST_ASSERT_TRUE(bonds_deserialize(&b, blob, sizeof blob));
    TEST_ASSERT_EQUAL_STRING("?\xf8", b.entry[0].name);
    uint8_t out[BONDS_BLOB_MAX];
    size_t n = bonds_serialize(&b, out, sizeof out);
    bonds_t back;
    TEST_ASSERT_TRUE(bonds_deserialize(&back, out, n));
    TEST_ASSERT_EQUAL_MEMORY(&b, &back, sizeof b);
}

static void test_deserialize_rejects_bad_blobs(void) {
    bonds_upsert(&b, A, 0x2540, "K2");
    uint8_t blob[BONDS_BLOB_MAX];
    size_t n = bonds_serialize(&b, blob, sizeof blob);
    bonds_t back;
    TEST_ASSERT_FALSE(bonds_deserialize(&back, blob, n - 1)); // truncated name
    TEST_ASSERT_EQUAL_UINT8(0, back.count);
    blob[0] = 9; // version
    TEST_ASSERT_FALSE(bonds_deserialize(&back, blob, n));
    blob[0] = 1;
    blob[1] = BONDS_MAX + 1; // count
    TEST_ASSERT_FALSE(bonds_deserialize(&back, blob, n));
    blob[1] = 1;
    blob[2 + 9] = BOND_NAME_MAX + 1; // name length
    TEST_ASSERT_FALSE(bonds_deserialize(&back, blob, sizeof blob));
    TEST_ASSERT_FALSE(bonds_deserialize(&back, blob, 1));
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
    RUN_TEST(test_deserialize_rejects_bad_blobs);
    return UNITY_END();
}

/*
 * xpc_unit_test.c — host-side in-process unit tests for the XPC object model
 * and its wire serialization (agent I).  Compiled with the host gcc against
 * src/xpc/xpc_message.c only; exits 0 when every check passes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "../../../src/mb_xpc.h"

static int g_pass, g_fail;

static void check(int cond, const char *name) {
    if (cond) {
        g_pass++;
        printf("PASS: xpc unit: %s\n", name);
    } else {
        g_fail++;
        printf("FAIL: xpc unit: %s\n", name);
    }
}

static void put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void test_roundtrip(void) {
    xpc_object_t d = xpc_dictionary_create(NULL, NULL, 0);
    check(d != NULL, "dictionary create");
    if (!d) return;

    xpc_dictionary_set_string(d, "s", "hello");
    xpc_dictionary_set_int64(d, "n", -1234567890123LL);
    xpc_dictionary_set_int64(d, "zero", 0);
    static const uint8_t bytes[5] = { 0xde, 0xad, 0x00, 0xbe, 0xef };
    xpc_dictionary_set_data(d, "d", bytes, sizeof(bytes));

    xpc_object_t arr = xpc_array_create(NULL, 0);
    check(arr != NULL, "array create empty");
    const char *tags[3] = { "alpha", "beta", "gamma" };
    for (int i = 0; i < 3; i++) {
        xpc_object_t s = xpc_string_create(tags[i]);
        check(s != NULL, "array append string create");
        if (!s) continue;
        xpc_array_append(arr, s);
        xpc_object_release(s); /* array owns its own reference */
    }
    check(xpc_array_get_count(arr) == 3, "array count after append");
    check(xpc_array_get_value(arr, 0) != NULL, "array get_value in range");
    check(xpc_array_get_value(arr, 7) == NULL, "array get_value out of range");
    check(xpc_array_get_string(arr, 7) == NULL, "array get_string out of range");
    check(xpc_array_get_string(arr, 2) &&
          strcmp(xpc_array_get_string(arr, 2), "gamma") == 0,
          "array get_string index 2");
    xpc_array_append(arr, xpc_string_create("delta"));
    check(xpc_array_get_count(arr) == 4, "array append_value path");
    /* Remove the extra entry by rebuilding the intended array. */
    xpc_object_t arr3 = xpc_array_create(NULL, 0);
    for (int i = 0; i < 3; i++) {
        xpc_object_t s = xpc_string_create(tags[i]);
        xpc_array_append(arr3, s);
        xpc_object_release(s);
    }
    xpc_dictionary_set_array(d, "tags", arr3);
    xpc_object_release(arr3);
    xpc_object_release(arr);

    check(strcmp(xpc_dictionary_get_string(d, "s"), "hello") == 0,
          "dictionary get string (pre-encode)");
    check(xpc_dictionary_get_int64(d, "n") == -1234567890123LL,
          "dictionary get int64 negative (pre-encode)");
    check(xpc_dictionary_get_int64(d, "zero") == 0,
          "dictionary get int64 zero (pre-encode)");
    check(xpc_dictionary_get_int64(d, "missing") == 0,
          "dictionary get missing int64 is 0");
    check(xpc_dictionary_get_string(d, "missing") == NULL,
          "dictionary get missing string is NULL");
    size_t dl = 0;
    const void *dp = xpc_dictionary_get_data(d, "d", &dl);
    check(dp != NULL && dl == sizeof(bytes) &&
          memcmp(dp, bytes, sizeof(bytes)) == 0,
          "dictionary get data (pre-encode)");
    dl = 99;
    check(xpc_dictionary_get_data(d, "s", &dl) == NULL && dl == 0,
          "dictionary get data wrong type clears length");
    xpc_object_t got_tags = xpc_dictionary_get_array(d, "tags");
    check(got_tags != NULL && xpc_array_get_count(got_tags) == 3,
          "dictionary get array (pre-encode)");
    check(xpc_dictionary_get_array(d, "s") == NULL,
          "dictionary get array wrong type");

    /* Overwrite and removal semantics. */
    xpc_dictionary_set_string(d, "s", "world");
    check(strcmp(xpc_dictionary_get_string(d, "s"), "world") == 0,
          "dictionary set string overwrites");
    xpc_object_t not_array = xpc_string_create("notarray");
    xpc_dictionary_set_array(d, "s", not_array);
    check(strcmp(xpc_dictionary_get_string(d, "s"), "world") == 0,
          "dictionary set array ignores non-array");
    xpc_object_release(not_array);

    mb_xpc_buf_t buf = { 0, 0, 0 };
    char err[256] = { 0 };
    int rc = mb_xpc_object_encode(d, &buf, err, sizeof(err));
    check(rc == MB_XPC_OK && buf.len > 0, "encode dictionary with array/data");
    if (rc == MB_XPC_OK) {
        xpc_object_t dec = mb_xpc_object_decode(buf.data, buf.len,
                                               err, sizeof(err));
        check(dec != NULL, "decode dictionary with array/data");
        if (dec) {
            check(xpc_dictionary_get_string(dec, "s") &&
                  strcmp(xpc_dictionary_get_string(dec, "s"), "world") == 0,
                  "decoded string matches");
            check(xpc_dictionary_get_int64(dec, "n") == -1234567890123LL,
                  "decoded int64 negative matches");
            check(xpc_dictionary_get_int64(dec, "zero") == 0,
                  "decoded int64 zero matches");
            size_t l2 = 0;
            const void *p2 = xpc_dictionary_get_data(dec, "d", &l2);
            check(p2 != NULL && l2 == sizeof(bytes) &&
                  memcmp(p2, bytes, sizeof(bytes)) == 0,
                  "decoded data matches (embedded NUL preserved)");
            xpc_object_t a2 = xpc_dictionary_get_array(dec, "tags");
            check(a2 != NULL && xpc_array_get_count(a2) == 3,
                  "decoded array count matches");
            if (a2) {
                int ok = 1;
                for (size_t i = 0; i < 3; i++) {
                    const char *s = xpc_array_get_string(a2, i);
                    if (!s || strcmp(s, tags[i]) != 0) ok = 0;
                }
                check(ok, "decoded array strings match");
            }
            xpc_release(dec);
        }
    }
    mb_xpc_buf_free(&buf);

    /* Removal and retain/release. */
    xpc_object_t before = xpc_dictionary_get_array(d, "tags");
    check(before != NULL, "array present before removal");
    xpc_dictionary_set_array(d, "tags", NULL);
    check(xpc_dictionary_get_array(d, "tags") == NULL,
          "set_array NULL removes the key");
    check(xpc_retain(d) == d, "xpc_retain returns the object");
    xpc_release(d);
    xpc_release(d);
}

static void test_invalid(void) {
    char err[256] = { 0 };
    xpc_object_t o = NULL;

    o = mb_xpc_object_decode(NULL, 0, err, sizeof(err));
    check(o == NULL && err[0], "decode empty/NULL payload is an error");
    err[0] = 0;
    o = mb_xpc_object_decode((const uint8_t *)"", 0, err, sizeof(err));
    check(o == NULL && err[0], "decode zero-length payload is an error");

    uint8_t bad_tag[2] = { 0x7f, 0x00 };
    err[0] = 0;
    o = mb_xpc_object_decode(bad_tag, sizeof(bad_tag), err, sizeof(err));
    check(o == NULL && err[0], "decode unknown tag is an error");

    uint8_t trunc[8] = { 0x02, 0x00, 0x00, 0x00, 0x05, 'a', 'b', 'c' };
    err[0] = 0;
    o = mb_xpc_object_decode(trunc, sizeof(trunc), err, sizeof(err));
    check(o == NULL && err[0], "decode truncated string is an error");

    uint8_t trailing[10] = { 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0x00 };
    err[0] = 0;
    o = mb_xpc_object_decode(trailing, sizeof(trailing), err, sizeof(err));
    check(o == NULL && err[0], "decode trailing bytes is an error");

    uint8_t dict_badkey[5 + 9 + 9];
    memset(dict_badkey, 0, sizeof(dict_badkey));
    dict_badkey[0] = 0x05;
    put_u32(dict_badkey + 1, 1);
    dict_badkey[5] = 0x01; /* key encoded as int64, not string */
    dict_badkey[14] = 0x01;
    err[0] = 0;
    o = mb_xpc_object_decode(dict_badkey, sizeof(dict_badkey),
                             err, sizeof(err));
    check(o == NULL && err[0], "decode non-string dictionary key is an error");

    uint8_t bigcount[5];
    bigcount[0] = 0x04;
    put_u32(bigcount + 1, 5000);
    err[0] = 0;
    o = mb_xpc_object_decode(bigcount, sizeof(bigcount), err, sizeof(err));
    check(o == NULL && err[0], "decode count over limit is an error");

    uint8_t deep[17 * 5 + 9];
    size_t pos = 0;
    for (int i = 0; i < 17; i++) {
        deep[pos++] = 0x04;
        put_u32(deep + pos, 1);
        pos += 4;
    }
    deep[pos++] = 0x01;
    memset(deep + pos, 0, 8);
    pos += 8;
    err[0] = 0;
    o = mb_xpc_object_decode(deep, pos, err, sizeof(err));
    check(o == NULL && err[0], "decode nesting over depth limit is an error");

    mb_xpc_buf_t buf = { 0, 0, 0 };
    err[0] = 0;
    int rc = mb_xpc_object_encode(NULL, &buf, err, sizeof(err));
    check(rc == MB_XPC_ERR && err[0], "encode NULL object is an error");
    mb_xpc_buf_free(&buf);

    check(xpc_string_create(NULL) == NULL, "string create NULL returns NULL");
    check(xpc_data_create(NULL, 1) == NULL,
          "data create NULL bytes with length returns NULL");
    xpc_object_t empty = xpc_data_create(NULL, 0);
    check(empty != NULL, "data create empty succeeds");
    xpc_release(empty);
    check(xpc_dictionary_get_string(NULL, "k") == NULL,
          "dictionary get on NULL returns NULL");
    check(xpc_array_get_count(NULL) == 0,
          "array count on NULL returns 0");
}

int main(void) {
    test_roundtrip();
    test_invalid();
    printf("xpc unit: Passed: %d  Failed: %d\n", g_pass, g_fail);
    return g_fail != 0;
}

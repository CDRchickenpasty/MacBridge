#import "foundation_io_test.h"
#include "../arm64_test.h"

#ifndef NULL
#define NULL ((void *)0)
#endif

extern int mb_fio_keyed_archive_available(void);
extern int mb_fio_keyed_unarchive_top(const unsigned char *bytes,
                                       unsigned long len,
                                       void ***out_keys,
                                       void ***out_objects,
                                       unsigned long *out_count,
                                       void **errp);
extern void mb_fio_keyed_free_top(void **keys, void **objects,
                                   unsigned long count);

int main(void) {
    @autoreleasepool {
        int avail_ok = (mb_fio_keyed_archive_available() == 1);

        NSMutableDictionary *root = [NSMutableDictionary dictionary];
        [root setObject:@"value" forKey:@"key"];
        [root setObject:[NSNumber numberWithLongLong:9] forKey:@"n"];
        NSData *arch = [NSKeyedArchiver archivedDataWithRootObject:root];
        const unsigned char *bytes = NULL;
        unsigned long len = 0;
        int data_ok = 0;
        if (arch && [arch length] > 8) {
            bytes = (const unsigned char *)[arch bytes];
            len = (unsigned long)[arch length];
            data_ok = 1;
        }
        void **keys = NULL;
        void **objs = NULL;
        unsigned long count = 0;
        void *err = NULL;
        int top_ok = (data_ok &&
            mb_fio_keyed_unarchive_top(bytes, len, &keys, &objs, &count,
                                       &err) == 1 &&
            err == NULL && count == 1 && keys != NULL && keys[0] != NULL &&
            objs != NULL && objs[0] != NULL);
        if (top_ok) mb_fio_keyed_free_top(keys, objs, count);

        NSMutableArray *shared = [NSMutableArray array];
        [shared addObject:@"shared"];
        NSMutableArray *list = [NSMutableArray array];
        [list addObject:shared];
        [list addObject:shared];
        NSData *larch = [NSKeyedArchiver archivedDataWithRootObject:list];
        id lback = [NSKeyedUnarchiver unarchiveObjectWithData:larch];
        int link_ok = 0;
        int link_arr = 0, link_cnt = 0, link_same = 0, link_str = 0;
        if (lback != nil && [lback isKindOfClass:[NSArray class]]) {
            link_arr = 1;
            NSArray *la = (NSArray *)lback;
            link_cnt = ([la count] == 2);
            id e0 = [la objectAtIndex:0];
            id e1 = [la count] == 2 ? [la objectAtIndex:1] : nil;
            link_same = (e0 != nil && e0 == e1);
            link_str = (e0 != nil && [e0 isKindOfClass:[NSArray class]] &&
                        [e0 count] == 1 &&
                        [(NSString *)[e0 objectAtIndex:0]
                            isEqualToString:@"shared"]);
            link_ok = (link_cnt && e0 != nil && link_same && link_str);
        }

        NSKeyedArchiver *aw = [[NSKeyedArchiver alloc] init];
        [aw encodeObject:@"one" forKey:@"k1"];
        [aw encodeInt:5 forKey:@"k2"];
        [aw finishEncoding];
        NSData *march = [aw encodedData];
        const unsigned char *mb = march ? (const unsigned char *)[march bytes]
                                        : NULL;
        unsigned long mlen = march ? (unsigned long)[march length] : 0;
        void **mk = NULL;
        void **mo = NULL;
        unsigned long mc = 0;
        void *merr = NULL;
        int multi_ok = (mb != NULL && mlen > 8 &&
            mb_fio_keyed_unarchive_top(mb, mlen, &mk, &mo, &mc, &merr) == 1 &&
            merr == NULL && mc == 2 && mk != NULL && mo != NULL &&
            mk[1] != NULL && mo[1] != NULL);
        if (multi_ok) mb_fio_keyed_free_top(mk, mo, mc);

        unsigned char badb[3] = { 'b', 'a', 'd' };
        void **bk = (void **)1;
        void **bo = (void **)1;
        unsigned long bc = 9;
        void *berr = NULL;
        int bad_ok = (mb_fio_keyed_unarchive_top(badb, 3, &bk, &bo, &bc,
                                                  &berr) == 0 &&
                      berr != NULL && bk == NULL && bo == NULL && bc == 0);

        if (avail_ok && top_ok && link_ok && multi_ok && bad_ok)
            mb_pass("agent-h-keyed-unarchive-data");
        else {
            mb_puts("dbg keyed-data avail=");
            mb_puts((char[]){ '0' + (int)(avail_ok != 0), 0 });
            mb_puts(" top=");
            mb_puts((char[]){ '0' + (int)(top_ok != 0), 0 });
            mb_puts(" link=");
            mb_puts((char[]){ '0' + (int)(link_ok != 0), 0 });
            mb_puts(" linkarr=");
            mb_puts((char[]){ '0' + (int)(link_arr != 0), 0 });
            mb_puts(" linkcnt=");
            mb_puts((char[]){ '0' + (int)(link_cnt != 0), 0 });
            mb_puts(" linksame=");
            mb_puts((char[]){ '0' + (int)(link_same != 0), 0 });
            mb_puts(" linkstr=");
            mb_puts((char[]){ '0' + (int)(link_str != 0), 0 });
            mb_puts(" multi=");
            mb_puts((char[]){ '0' + (int)(multi_ok != 0), 0 });
            mb_puts(" bad=");
            mb_puts((char[]){ '0' + (int)(bad_ok != 0), '\n', 0 });
            mb_fail("agent-h-keyed-unarchive-data", 1);
        }
    }
    return 0;
}

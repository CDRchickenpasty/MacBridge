/*
 * agent-f-ct-framesetter.c — guest test: CTFramesetter/CTFrame greedy
 * wrapping, line origins, vertical clipping and framesetter-owned copy.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"
#include "../../../src/mb_ct.h"

int main(void) {
    const int W = 32, H = 40;
    const mb_size stride = 128;
    unsigned char fb[32 * 40 * 4];
    af_zero(fb, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(32, 40, 128, fb);
    if (!ctx) mb_fail("agent-f-ct-framesetter", 1);
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &blue);

    CFAttributedStringRef text = mb_ct_attributed_create("AAAA AAAA AAAA");
    if (!text) mb_fail("agent-f-ct-framesetter", 2);
    CTFramesetterRef fs = CTFramesetterCreateWithAttributedString(text);
    if (!fs) mb_fail("agent-f-ct-framesetter", 3);
    mb_ct_attributed_release(text);

    CGPathRef path = CGPathCreateMutable();
    if (!path) mb_fail("agent-f-ct-framesetter", 4);
    CGRect box = { { 0.0, 0.0 }, { 30.0, 40.0 } };
    CGPathAddRect(path, 0, &box);
    CTFrameRef frame = CTFramesetterCreateFrame(fs, path);
    if (!frame || CTFrameGetLineCount(frame) != 3)
        mb_fail("agent-f-ct-framesetter", 5);
    CTFrameDraw(frame, ctx);
    af_expect_px("agent-f-ct-framesetter", 6, fb, stride, W, H,
                 1, 0, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-framesetter", 7, fb, stride, W, H,
                 1, 10, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-framesetter", 8, fb, stride, W, H,
                 1, 20, 0, 0, 255, 255);
    CTFrameRelease(frame);

    CGPathRef shortp = CGPathCreateMutable();
    if (!shortp) mb_fail("agent-f-ct-framesetter", 9);
    CGRect shortbox = { { 0.0, 0.0 }, { 30.0, 15.0 } };
    CGPathAddRect(shortp, 0, &shortbox);
    frame = CTFramesetterCreateFrame(fs, shortp);
    if (!frame || CTFrameGetLineCount(frame) != 1)
        mb_fail("agent-f-ct-framesetter", 10);
    CTFrameRelease(frame);
    CGPathRelease(shortp);

    CGPathRef emptyp = CGPathCreateMutable();
    if (!emptyp || CTFramesetterCreateFrame(fs, emptyp) != 0)
        mb_fail("agent-f-ct-framesetter", 11);
    if (CTFramesetterCreateFrame(fs, 0) != 0)
        mb_fail("agent-f-ct-framesetter", 12);
    CGPathRelease(emptyp);
    CGPathRelease(path);
    CTFramesetterRelease(fs);
    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-ct-framesetter", af_fnv1a(fb, sizeof(fb)));
    return 0;
}

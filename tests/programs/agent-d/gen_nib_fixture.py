#!/usr/bin/env python3
"""Generate agent D's nib fixture keyed archive (bplist00).

Usage: gen_nib_fixture.py <output.nib>

Writes the graph consumed by agent D's nib loader through agent H's
mb_fio_keyed_unarchive_top() contract: $version 100000, $archiver
"NSKeyedArchiver", $top with the window/field/button/menu entries and
four NSNibOutletConnector entries, and $objects with AppKit class
dictionaries (no -initWithCoder:), NSValue rect payloads and NSArrays.
"""
import os
import plistlib
import sys


def build_archive():
    uid = plistlib.UID

    def class_info(name, classes):
        return {"$classname": name, "$classes": list(classes)}

    def rect_value(rect):
        return {"$class": uid(18), "NS.special": 3, "NS.rectval": rect}

    def outlet(source, destination, label):
        return {
            "$class": uid(14),
            "NSSource": source,
            "NSDestination": destination,
            "NSLabel": label,
        }

    objects = [
        "$null",                                              # 0
        {                                                     # 1 NSWindow
            "$class": uid(2),
            "NSFrame": uid(19),
            "NSTitle": "DNibWindow",
            "NSWindowStyleMask": 3,
            "NSBackingStoreType": 2,
        },
        class_info("NSWindow", ["NSWindow", "NSResponder", "NSObject"]),  # 2
        {                                                     # 3 NSView
            "$class": uid(4),
            "NSFrame": uid(20),
            "NSSubviews": uid(24),
        },
        class_info("NSView",
                   ["NSView", "NSResponder", "NSObject"]),   # 4
        {                                                     # 5 NSTextField
            "$class": uid(6),
            "NSFrame": uid(21),
            "NSTextFieldString": "NibLabel",
            "NSEditable": False,
        },
        class_info("NSTextField",
                   ["NSTextField", "NSControl", "NSView", "NSResponder",
                    "NSObject"]),                             # 6
        {                                                     # 7 NSButton
            "$class": uid(8),
            "NSFrame": uid(22),
            "NSTitle": "NibButton",
        },
        class_info("NSButton",
                   ["NSButton", "NSControl", "NSView", "NSResponder",
                    "NSObject"]),                             # 8
        {                                                     # 9 NSMenu
            "$class": uid(10),
            "NSTitle": "DNibMenu",
            "NSItems": uid(25),
        },
        class_info("NSMenu", ["NSMenu", "NSObject"]),         # 10
        {                                                     # 11 NSMenuItem
            "$class": uid(12),
            "NSTitle": "DNibItem",
            "NSAction": "nibMenuAction:",
            "NSEnabled": True,
        },
        class_info("NSMenuItem", ["NSMenuItem", "NSObject"]),  # 12
        outlet(uid(1), uid(3), "setContentView:"),            # 13
        class_info("NSNibOutletConnector",
                   ["NSNibOutletConnector", "NSNibConnector",
                    "NSObject"]),                             # 14
        outlet(uid(5), uid(1), "setDelegate:"),               # 15
        outlet(uid(7), uid(1), "setTarget:"),                 # 16
        outlet(uid(7), "nibAction:", "setAction:"),           # 17
        class_info("NSValue", ["NSValue", "NSObject"]),       # 18
        rect_value("{{40, 40}, {320, 200}}"),                 # 19 window
        rect_value("{{0, 0}, {320, 200}}"),                   # 20 view
        rect_value("{{16, 16}, {200, 24}}"),                  # 21 field
        rect_value("{{16, 56}, {120, 28}}"),                  # 22 button
        class_info("NSArray", ["NSArray", "NSObject"]),       # 23
        {"$class": uid(23), "NS.objects": [uid(5), uid(7)]},  # 24 subviews
        {"$class": uid(23), "NS.objects": [uid(11)]},         # 25 menu items
    ]

    return {
        "$version": 100000,
        "$archiver": "NSKeyedArchiver",
        "$top": {
            "root": uid(1),
            "field": uid(5),
            "button": uid(7),
            "menu": uid(9),
            "connContentView": uid(13),
            "connFieldDelegate": uid(15),
            "connButtonTarget": uid(16),
            "connButtonAction": uid(17),
        },
        "$objects": objects,
    }


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: gen_nib_fixture.py <output.nib>")
    out = sys.argv[1]
    parent = os.path.dirname(os.path.abspath(out))
    if parent:
        os.makedirs(parent, exist_ok=True)
    data = plistlib.dumps(build_archive(), fmt=plistlib.FMT_BINARY,
                          sort_keys=False)
    with open(out, "wb") as f:
        f.write(data)


if __name__ == "__main__":
    main()

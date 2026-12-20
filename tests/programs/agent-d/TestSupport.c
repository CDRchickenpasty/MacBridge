/*
 * TestSupport.c — tiny ARM64 dylib embedded in TestApp.app/Contents/Frameworks.
 * Exports a const string used as the label text, proving that the bundle
 * loader resolves Contents/Frameworks relative dylibs and their exports.
 */
static const char g_message[] = "Hello";

const char *mb_test_message(void) {
    return g_message;
}

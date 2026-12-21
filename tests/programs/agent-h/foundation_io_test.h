/*
 * foundation_io_test.h — Objective-C declarations for the agent H guest
 * tests (no Apple SDK).  Reuses agent C's minimal Foundation declarations
 * and adds the agent H classes, constants and NSRange.
 */
#ifndef AGENT_H_FOUNDATION_IO_TEST_H
#define AGENT_H_FOUNDATION_IO_TEST_H

#include "../agent-c/objc_test.h"

extern char *getenv(const char *name);

typedef struct {
    NSUInteger location;
    NSUInteger length;
} NSRange;

static inline NSRange NSMakeRange(NSUInteger location, NSUInteger length) {
    NSRange r;
    r.location = location;
    r.length = length;
    return r;
}

enum {
    NSPropertyListOpenStepFormat = 1,
    NSPropertyListXMLFormat_v1_0 = 100,
    NSPropertyListBinaryFormat_v1_0 = 200
};

enum {
    NSPropertyListImmutable = 0,
    NSPropertyListMutableContainers = 1,
    NSPropertyListMutableContainersAndLeaves = 2
};

enum {
    NSJSONReadingMutableContainers = 1u << 0,
    NSJSONReadingMutableLeaves = 1u << 1,
    NSJSONReadingAllowFragments = 1u << 2,
    NSJSONWritingPrettyPrinted = 1u << 0,
    NSJSONWritingSortedKeys = 1u << 1
};

enum {
    NSRegularExpressionCaseInsensitive = 1u << 0,
    NSRegularExpressionAllowCommentsAndWhitespace = 1u << 1,
    NSRegularExpressionIgnoreMetacharacters = 1u << 2,
    NSRegularExpressionDotMatchesLineSeparators = 1u << 3,
    NSRegularExpressionAnchorMatchesBeginningOfLine = 1u << 4,
    NSRegularExpressionAnchorMatchesEndOfLine = 1u << 5,
    NSRegularExpressionUseUnixLineSeparators = 1u << 6,
    NSRegularExpressionUseUnicodeWordBoundaries = 1u << 7
};

@interface NSData (AgentHFileOps)
+ (instancetype)dataWithContentsOfFile:(NSString *)path;
- (BOOL)writeToFile:(NSString *)path atomically:(BOOL)useAuxiliaryFile;
@end

@interface NSFileManager : NSObject
+ (NSFileManager *)defaultManager;
- (BOOL)fileExistsAtPath:(NSString *)path;
- (BOOL)createDirectoryAtPath:(NSString *)path
  withIntermediateDirectories:(BOOL)createIntermediates
                   attributes:(NSDictionary *)attributes
                        error:(NSError **)error;
- (BOOL)createDirectoryAtPath:(NSString *)path
                   attributes:(NSDictionary *)attributes;
- (BOOL)removeItemAtPath:(NSString *)path error:(NSError **)error;
- (NSArray *)contentsOfDirectoryAtPath:(NSString *)path
                                  error:(NSError **)error;
@end

@interface NSURL : NSObject
+ (instancetype)fileURLWithPath:(NSString *)path;
+ (instancetype)fileURLWithPath:(NSString *)path isDirectory:(BOOL)isDir;
- (NSString *)path;
- (BOOL)isFileURL;
@end

@interface NSPropertyListSerialization : NSObject
+ (id)propertyListWithData:(NSData *)data
                   options:(NSUInteger)opt
                    format:(NSUInteger *)format
                     error:(NSError **)error;
+ (NSData *)dataWithPropertyList:(id)plist
                          format:(NSUInteger)format
                         options:(NSUInteger)opt
                           error:(NSError **)error;
+ (BOOL)propertyList:(id)plist isValidForFormat:(NSUInteger)format;
@end

@interface NSNull : NSObject
+ (instancetype)null;
- (NSString *)description;
@end

@interface NSJSONSerialization : NSObject
+ (id)JSONObjectWithData:(NSData *)data
                 options:(NSUInteger)opt
                   error:(NSError **)error;
+ (NSData *)dataWithJSONObject:(id)obj
                       options:(NSUInteger)opt
                         error:(NSError **)error;
+ (BOOL)isValidJSONObject:(id)obj;
@end

@interface NSUserDefaults : NSObject
+ (NSUserDefaults *)standardUserDefaults;
- (id)objectForKey:(NSString *)defaultName;
- (void)setObject:(id)value forKey:(NSString *)defaultName;
- (void)removeObjectForKey:(NSString *)defaultName;
- (NSString *)stringForKey:(NSString *)defaultName;
- (NSInteger)integerForKey:(NSString *)defaultName;
- (BOOL)boolForKey:(NSString *)defaultName;
- (double)doubleForKey:(NSString *)defaultName;
- (void)registerDefaults:(NSDictionary *)registrationDictionary;
- (BOOL)synchronize;
@end

@interface NSBundle : NSObject
+ (NSBundle *)mainBundle;
- (NSString *)bundlePath;
- (NSString *)pathForResource:(NSString *)name ofType:(NSString *)ext;
@end

@interface NSDate : NSObject
+ (instancetype)date;
+ (instancetype)dateWithTimeIntervalSince1970:(double)ti;
- (double)timeIntervalSince1970;
- (BOOL)isEqual:(id)object;
@end

@interface NSRegularExpression : NSObject
+ (instancetype)regularExpressionWithPattern:(NSString *)pattern
                                     options:(NSUInteger)options
                                       error:(NSError **)error;
- (NSUInteger)numberOfMatchesInString:(NSString *)string
                             options:(NSUInteger)options
                               range:(NSRange)range;
@end

#endif

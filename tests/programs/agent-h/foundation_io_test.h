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
- (NSString *)pathForResource:(NSString *)name
                       ofType:(NSString *)ext
                  inDirectory:(NSString *)subpath;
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

/* ------------------------------------------------------ Wave 3 declarations */

enum {
    NSNumberFormatterNoStyle = 0,
    NSNumberFormatterDecimalStyle = 1,
    NSNumberFormatterCurrencyStyle = 2,
    NSNumberFormatterPercentStyle = 3,
    NSNumberFormatterScientificStyle = 4,
    NSNumberFormatterSpellOutStyle = 5
};

enum {
    NSCalendarUnitEra = 1u << 1,
    NSCalendarUnitYear = 1u << 2,
    NSCalendarUnitMonth = 1u << 3,
    NSCalendarUnitDay = 1u << 4,
    NSCalendarUnitHour = 1u << 5,
    NSCalendarUnitMinute = 1u << 6,
    NSCalendarUnitSecond = 1u << 7,
    NSCalendarUnitWeekday = 1u << 9
};

enum {
    NSURLSessionTaskStateRunning = 0,
    NSURLSessionTaskStateSuspended = 1,
    NSURLSessionTaskStateCanceling = 2,
    NSURLSessionTaskStateCompleted = 3
};

enum {
    NSURLErrorCancelled = -999,
    NSURLErrorUnsupportedURL = -1002,
    NSURLErrorCannotConnectToHost = -1004
};

@interface NSValue : NSObject
+ (instancetype)valueWithBytes:(const void *)value
                      objCType:(const char *)type;
+ (instancetype)valueWithPointer:(const void *)pointer;
+ (instancetype)valueWithRange:(NSRange)range;
- (void)getValue:(void *)value;
- (const char *)objCType;
- (const void *)pointerValue;
@end

@interface NSIndexSet : NSObject
+ (instancetype)indexSet;
+ (instancetype)indexSetWithIndex:(NSUInteger)index;
+ (instancetype)indexSetWithIndexesInRange:(NSRange)range;
- (NSUInteger)count;
- (BOOL)containsIndex:(NSUInteger)index;
- (NSUInteger)firstIndex;
- (NSUInteger)lastIndex;
- (BOOL)isEqualToIndexSet:(NSIndexSet *)other;
@end

@interface NSKeyedArchiver : NSObject
+ (NSData *)archivedDataWithRootObject:(id)root;
- (instancetype)init;
- (instancetype)initRequiringSecureCoding:(BOOL)flag;
- (instancetype)initForWritingWithMutableData:(NSData *)data;
- (void)setRequiresSecureCoding:(BOOL)flag;
- (BOOL)requiresSecureCoding;
- (void)encodeObject:(id)object forKey:(NSString *)key;
- (void)encodeObject:(id)object;
- (void)encodeBool:(BOOL)value forKey:(NSString *)key;
- (void)encodeInt:(int)value forKey:(NSString *)key;
- (void)encodeInt64:(long long)value forKey:(NSString *)key;
- (void)encodeInteger:(NSInteger)value forKey:(NSString *)key;
- (void)encodeFloat:(float)value forKey:(NSString *)key;
- (void)encodeDouble:(double)value forKey:(NSString *)key;
- (void)encodeBytes:(const void *)bytes
             length:(NSUInteger)length
             forKey:(NSString *)key;
- (void)finishEncoding;
- (NSData *)encodedData;
- (BOOL)allowsKeyedCoding;
@end

@interface NSKeyedUnarchiver : NSObject
+ (id)unarchiveObjectWithData:(NSData *)data;
- (instancetype)initForReadingWithData:(NSData *)data;
- (id)decodeObjectForKey:(NSString *)key;
- (BOOL)containsValueForKey:(NSString *)key;
- (BOOL)decodeBoolForKey:(NSString *)key;
- (int)decodeInt32ForKey:(NSString *)key;
- (long long)decodeInt64ForKey:(NSString *)key;
- (float)decodeFloatForKey:(NSString *)key;
- (double)decodeDoubleForKey:(NSString *)key;
- (NSInteger)decodeIntegerForKey:(NSString *)key;
- (const void *)decodeBytesForKey:(NSString *)key
                   returnedLength:(NSUInteger *)lengthp;
- (id)decodeObjectOfClass:(Class)cls forKey:(NSString *)key;
+ (id)unarchivedObjectOfClass:(Class)cls
                     fromData:(NSData *)data
                        error:(NSError **)error;
- (void)setRequiresSecureCoding:(BOOL)flag;
- (BOOL)requiresSecureCoding;
- (void)finishDecoding;
- (BOOL)allowsKeyedCoding;
@end

@interface NSLocale : NSObject
+ (NSLocale *)currentLocale;
+ (instancetype)localeWithLocaleIdentifier:(NSString *)identifier;
- (NSString *)localeIdentifier;
- (id)objectForKey:(NSString *)key;
@end

@interface NSTimeZone : NSObject
+ (instancetype)timeZoneWithName:(NSString *)name;
+ (instancetype)timeZoneForSecondsFromGMT:(NSInteger)seconds;
+ (NSTimeZone *)systemTimeZone;
+ (NSTimeZone *)localTimeZone;
- (NSString *)name;
- (NSInteger)secondsFromGMT;
- (BOOL)isDaylightSavingTime;
- (BOOL)isEqualToTimeZone:(NSTimeZone *)other;
@end

@interface NSDateComponents : NSObject
- (NSInteger)year;
- (void)setYear:(NSInteger)year;
- (NSInteger)month;
- (void)setMonth:(NSInteger)month;
- (NSInteger)day;
- (void)setDay:(NSInteger)day;
- (NSInteger)hour;
- (void)setHour:(NSInteger)hour;
- (NSInteger)minute;
- (void)setMinute:(NSInteger)minute;
- (NSInteger)second;
- (void)setSecond:(NSInteger)second;
- (NSInteger)weekday;
@end

@interface NSCalendar : NSObject
+ (NSCalendar *)currentCalendar;
+ (instancetype)calendarWithIdentifier:(NSString *)identifier;
- (NSTimeZone *)timeZone;
- (void)setTimeZone:(NSTimeZone *)tz;
- (NSDateComponents *)components:(NSUInteger)units
                        fromDate:(NSDate *)date;
- (NSDate *)dateFromComponents:(NSDateComponents *)components;
@end

@interface NSDateFormatter : NSObject
- (instancetype)init;
- (void)setDateFormat:(NSString *)format;
- (NSString *)dateFormat;
- (void)setLocale:(NSLocale *)locale;
- (NSLocale *)locale;
- (void)setTimeZone:(NSTimeZone *)tz;
- (NSTimeZone *)timeZone;
- (void)setCalendar:(NSCalendar *)calendar;
- (NSCalendar *)calendar;
- (NSString *)stringFromDate:(NSDate *)date;
- (NSDate *)dateFromString:(NSString *)string;
@end

@interface NSNumberFormatter : NSObject
- (instancetype)init;
- (void)setNumberStyle:(NSInteger)style;
- (NSInteger)numberStyle;
- (void)setLocale:(NSLocale *)locale;
- (NSLocale *)locale;
- (void)setUsesGroupingSeparator:(BOOL)flag;
- (BOOL)usesGroupingSeparator;
- (void)setMinimumFractionDigits:(NSInteger)value;
- (NSInteger)minimumFractionDigits;
- (void)setMaximumFractionDigits:(NSInteger)value;
- (NSInteger)maximumFractionDigits;
- (void)setMinimumIntegerDigits:(NSInteger)value;
- (NSInteger)minimumIntegerDigits;
- (void)setMaximumIntegerDigits:(NSInteger)value;
- (NSInteger)maximumIntegerDigits;
- (NSString *)stringFromNumber:(NSNumber *)number;
- (NSNumber *)numberFromString:(NSString *)string;
@end

@interface NSProcessInfo : NSObject
+ (NSProcessInfo *)processInfo;
- (NSArray *)arguments;
- (NSDictionary *)environment;
- (NSString *)processName;
- (int)processIdentifier;
@end

@interface NSFileHandle : NSObject
+ (instancetype)fileHandleForReadingAtPath:(NSString *)path;
+ (instancetype)fileHandleForWritingAtPath:(NSString *)path;
- (int)fileDescriptor;
- (NSData *)readDataOfLength:(NSUInteger)length;
- (NSData *)readDataToEndOfFile;
- (void)writeData:(NSData *)data;
- (void)seekToFileOffset:(unsigned long long)offset;
- (unsigned long long)offsetInFile;
- (void)closeFile;
@end

@interface NSTimer : NSObject
+ (NSTimer *)timerWithTimeInterval:(double)interval
                            target:(id)target
                          selector:(SEL)selector
                          userInfo:(id)userInfo
                           repeats:(BOOL)repeats;
+ (NSTimer *)scheduledTimerWithTimeInterval:(double)interval
                                     target:(id)target
                                   selector:(SEL)selector
                                   userInfo:(id)userInfo
                                    repeats:(BOOL)repeats;
- (void)fire;
- (void)invalidate;
- (BOOL)isValid;
- (double)timeInterval;
- (id)userInfo;
@end

@interface NSRunLoop (AgentHTimer)
- (void)addTimer:(NSTimer *)timer forMode:(NSString *)mode;
@end

@interface NSURL : NSObject
+ (instancetype)fileURLWithPath:(NSString *)path;
+ (instancetype)fileURLWithPath:(NSString *)path isDirectory:(BOOL)isDir;
+ (instancetype)URLWithString:(NSString *)string;
- (NSString *)path;
- (BOOL)isFileURL;
- (NSString *)absoluteString;
- (NSString *)scheme;
- (NSString *)host;
- (NSNumber *)port;
- (NSString *)query;
@end

@interface NSURLRequest : NSObject
+ (instancetype)requestWithURL:(NSURL *)url;
- (NSURL *)URL;
- (NSString *)HTTPMethod;
- (NSData *)HTTPBody;
- (NSDictionary *)allHTTPHeaderFields;
- (NSString *)valueForHTTPHeaderField:(NSString *)field;
@end

@interface NSMutableURLRequest : NSURLRequest
- (void)setURL:(NSURL *)url;
- (void)setHTTPMethod:(NSString *)method;
- (void)setHTTPBody:(NSData *)body;
- (void)setValue:(NSString *)value forHTTPHeaderField:(NSString *)field;
@end

@interface NSURLResponse : NSObject
- (NSURL *)URL;
- (NSString *)MIMEType;
- (long long)expectedContentLength;
- (NSString *)textEncodingName;
@end

@interface NSHTTPURLResponse : NSURLResponse
- (NSInteger)statusCode;
- (NSDictionary *)allHeaderFields;
- (NSString *)valueForHTTPHeaderField:(NSString *)field;
@end

@interface NSURLSession : NSObject
+ (NSURLSession *)sharedSession;
- (id)dataTaskWithURL:(NSURL *)url
    completionHandler:(void (^)(NSData *data, NSURLResponse *response,
                                NSError *error))handler;
- (id)dataTaskWithRequest:(NSURLRequest *)request
        completionHandler:(void (^)(NSData *data, NSURLResponse *response,
                                    NSError *error))handler;
@end

@interface NSURLSessionTask : NSObject
- (void)resume;
- (void)cancel;
- (NSInteger)state;
- (NSURLResponse *)response;
- (NSError *)error;
@end

#endif

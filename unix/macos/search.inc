// Разбирает запрос один раз перед фильтрацией таблицы. Для имён используются
// правила Foundation, поля размера и календарной даты сравниваются как числа.
@interface ZylQuery : NSObject
@property(copy) NSString *name;
@property(strong) NSPredicate *pattern;
@property(copy) NSArray<NSPredicate *> *limits;
- (instancetype)initWithString:(NSString *)query;
- (BOOL)matches:(NSString *)name size:(NSNumber *)size day:(NSUInteger)day directory:(BOOL)folder;
@end

@implementation ZylQuery
- (instancetype)initWithString:(NSString *)query {
    if (!(self = [super init])) return nil;
    NSMutableArray *names = [NSMutableArray array], *limits = [NSMutableArray array];
    for (NSString *token in [query componentsSeparatedByCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet]) {
        if (!token.length) continue;
        NSString *part = token.lowercaseString;
        BOOL date = [part hasPrefix:@"date:"];
        if (!date && ![part hasPrefix:@"size:"]) { [names addObject:token]; continue; }
        NSScanner *scan = [NSScanner scannerWithString:[part substringFromIndex:5]];
        NSString *op = nil;
        [scan scanCharactersFromSet:[NSCharacterSet characterSetWithCharactersInString:@"<>="] intoString:&op];
        if (!op) op = @"=";
        if (![@[@"<", @"<=", @"=", @">=", @">"] containsObject:op]) { [names addObject:token]; continue; }
        double bound = 0;
        if (date) {
            NSString *value = [scan.string substringFromIndex:scan.scanLocation];
            NSDateFormatter *formatter = [NSDateFormatter new];
            formatter.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
            formatter.dateFormat = @"yyyy-MM-dd";
            NSDate *parsed = [formatter dateFromString:value];
            if (!parsed || ![[formatter stringFromDate:parsed] isEqual:value]) { [names addObject:token]; continue; }
            bound = [value stringByReplacingOccurrencesOfString:@"-" withString:@""].doubleValue;
        } else {
            if (![scan scanDouble:&bound] || !isfinite(bound) || bound < 0) { [names addObject:token]; continue; }
            NSString *unit = [scan.string substringFromIndex:scan.scanLocation];
            NSNumber *factor = @{@"":@1, @"b":@1, @"kb":@1024, @"mb":@(1<<20), @"gb":@(1<<30),
                @"kib":@1024, @"mib":@(1<<20), @"gib":@(1<<30)}[unit];
            if (!factor) { [names addObject:token]; continue; }
            bound *= factor.doubleValue;
        }
        [limits addObject:[NSPredicate predicateWithBlock:^BOOL(NSArray *row, NSDictionary *bindings) {
            double value = [row[date ? 1 : 0] doubleValue];
            if ((date && !value) || (!date && [row[2] boolValue])) return NO;
            if ([op isEqual:@"<"]) return value < bound;
            if ([op isEqual:@"<="]) return value <= bound;
            if ([op isEqual:@">"]) return value > bound;
            if ([op isEqual:@">="]) return value >= bound;
            return value == bound;
        }]];
    }
    _limits = limits;
    _name = [names componentsJoinedByString:@" "];
    if ([_name containsString:@"*"] || [_name containsString:@"?"]) _pattern = [NSPredicate predicateWithFormat:@"SELF LIKE[cd] %@", _name];
    return self;
}

- (BOOL)matches:(NSString *)name size:(NSNumber *)size day:(NSUInteger)day directory:(BOOL)folder {
    if (_name.length && !(_pattern ? [_pattern evaluateWithObject:name] : [name localizedCaseInsensitiveContainsString:_name])) return NO;
    for (NSPredicate *limit in _limits)
        if (![limit evaluateWithObject:@[size ?: @0, @(day), @(folder)]]) return NO;
    return YES;
}
@end

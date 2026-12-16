// Источники боковой панели. Читаются только корни томов и провайдеров
// File Provider, без обхода содержимого облака и загрузки файлов.
@interface ZylPlace : NSObject
@property(copy) NSString *title, *symbol, *application;
@property(strong) NSURL *url;
@end

@implementation ZylPlace
+ (instancetype)named:(NSString *)title url:(NSURL *)url symbol:(NSString *)symbol {
    ZylPlace *place = [ZylPlace new];
    place.title = title;
    place.url = url;
    place.symbol = symbol;
    return place;
}

+ (NSArray<ZylPlace *> *)volumes {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSMutableArray *result = [NSMutableArray array];
    NSArray *keys = @[NSURLVolumeIsLocalKey, NSURLVolumeIsInternalKey, NSURLVolumeIsBrowsableKey];
    NSArray *volumes = [fm mountedVolumeURLsIncludingResourceValuesForKeys:keys options:NSVolumeEnumerationSkipHiddenVolumes];
    NSURL *root = [NSURL fileURLWithPath:@"/" isDirectory:YES];
    [result addObject:[self named:[fm displayNameAtPath:root.path] url:root symbol:@"internaldrive"]];
    for (NSURL *url in volumes) {
        if ([url.path isEqual:@"/"]) continue;
        NSDictionary *info = [url resourceValuesForKeys:keys error:nil];
        if (![info[NSURLVolumeIsLocalKey] boolValue] || ![info[NSURLVolumeIsBrowsableKey] boolValue]) continue;
        NSString *icon = [info[NSURLVolumeIsInternalKey] boolValue] ? @"internaldrive" : @"externaldrive";
        [result addObject:[self named:[fm displayNameAtPath:url.path] url:url symbol:icon]];
    }
    return result;
}

+ (NSArray<ZylPlace *> *)cloudRoots {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSURL *home = fm.homeDirectoryForCurrentUser;
    NSURL *library = [home URLByAppendingPathComponent:@"Library" isDirectory:YES];
    NSURL *providers = [library URLByAppendingPathComponent:@"CloudStorage" isDirectory:YES];
    NSURL *icloud = [library URLByAppendingPathComponent:@"Mobile Documents/com~apple~CloudDocs" isDirectory:YES];
    NSMutableArray *roots = [NSMutableArray arrayWithObject:icloud];
    NSArray *domains = [fm contentsOfDirectoryAtURL:providers includingPropertiesForKeys:@[NSURLIsDirectoryKey]
        options:NSDirectoryEnumerationSkipsHiddenFiles error:nil];
    [roots addObjectsFromArray:[domains sortedArrayUsingComparator:^NSComparisonResult(NSURL *a, NSURL *b) {
        return [a.lastPathComponent localizedStandardCompare:b.lastPathComponent];
    }] ?: @[]];
    for (NSString *name in @[@"Dropbox", @"Google Drive", @"OneDrive"])
        [roots addObject:[home URLByAppendingPathComponent:name isDirectory:YES]];
    NSMutableSet *ids = [NSMutableSet set];
    NSCountedSet *names = [NSCountedSet set];
    NSMutableArray *result = [NSMutableArray array];
    for (NSURL *url in roots) {
        NSURL *resolved = url.URLByResolvingSymlinksInPath;
        NSDictionary *info = [resolved resourceValuesForKeys:@[NSURLIsDirectoryKey, NSURLFileResourceIdentifierKey] error:nil];
        if (![info[NSURLIsDirectoryKey] boolValue]) continue;
        id identity = info[NSURLFileResourceIdentifierKey] ?: resolved.path;
        if ([ids containsObject:identity]) continue;
        [ids addObject:identity];
        NSString *name = [url isEqual:icloud] ? @"iCloud Drive" : [url.lastPathComponent componentsSeparatedByString:@"-"].firstObject;
        if ([name isEqual:@"GoogleDrive"]) name = @"Google Drive";
        if (!name.length || [name containsString:@"@"]) name = @"Cloud";
        [names addObject:name];
        NSUInteger number = [names countForObject:name];
        ZylPlace *place = [self named:number > 1 ? [name stringByAppendingFormat:@" (%lu)", (unsigned long)number] : name
            url:resolved symbol:[url isEqual:icloud] ? @"icloud" : @"cloud"];
        place.application = @{@"Dropbox":@"com.getdropbox.dropbox", @"Google Drive":@"com.google.drivefs",
                              @"OneDrive":@"com.microsoft.OneDrive"}[name];
        [result addObject:place];
    }
    return result;
}
@end

// Сопоставляет предпочтения macOS с языками Zyl и загружает локальные
// ресурсы AppKit. Системный режим учитывает весь упорядоченный список.
static NSDictionary<NSString *, NSString *> *ZylLanguageNames(void) {
    return @{@"en":@"English", @"zh":@"简体中文", @"es":@"Español", @"fr":@"Français",
             @"pt":@"Português", @"ru":@"Русский", @"de":@"Deutsch", @"ja":@"日本語",
             @"ko":@"한국어", @"it":@"Italiano", @"kk":@"Қазақша"};
}

static NSString *ZylLanguage(const char *setting, NSArray<NSString *> *preferred) {
    NSString *choice = setting ? @(setting) : nil;
    NSDictionary *names = ZylLanguageNames();
    if (choice && names[choice]) return choice;
    NSMutableArray *available = [NSMutableArray arrayWithObject:@"en"];
    for (NSString *code in names) {
        if (![code isEqual:@"en"]) [available addObject:[code isEqual:@"zh"] ? @"zh-Hans" : code];
    }
    NSString *match = [NSBundle preferredLocalizationsFromArray:available forPreferences:preferred].firstObject;
    return [match isEqual:@"zh-Hans"] ? @"zh" : (match ?: @"en");
}

static NSDictionary *ZylDictionary(NSBundle *bundle, NSString *language) {
    NSURL *url = [bundle URLForResource:language withExtension:@"json" subdirectory:@"Languages"];
    NSError *error = nil;
    NSData *data = url ? [NSData dataWithContentsOfURL:url options:0 error:&error] : nil;
    id words = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:&error] : nil;
    if ([words isKindOfClass:NSDictionary.class] && [words count]) return words;
    NSLog(@"Zyl: %@ (%@)", language, error.localizedDescription ?: @"Missing language resource");
    return [language isEqual:@"en"] ? @{} : ZylDictionary(bundle, @"en");
}

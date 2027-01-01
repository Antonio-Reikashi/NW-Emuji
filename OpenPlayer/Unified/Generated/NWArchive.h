#import <Foundation/Foundation.h>
NS_ASSUME_NONNULL_BEGIN
@interface NWPSPArchiveMember:NSObject
@property(nonatomic,readonly,nullable) NSURL *temporaryURL;
@property(nonatomic,readonly) NSString *name;
@end
@interface NWPSPArchiveReader:NSObject
+ (nullable NSArray<NWPSPArchiveMember *> *)extract:(NSURL *)url into:(NSURL *)directory error:(NSError **)error;
@end
NS_ASSUME_NONNULL_END

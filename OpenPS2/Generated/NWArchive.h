#import <Foundation/Foundation.h>
NS_ASSUME_NONNULL_BEGIN
@interface NWArchiveMember:NSObject
@property(nonatomic,readonly,nullable) NSURL *temporaryURL;
@property(nonatomic,readonly) NSString *name;
@end
@interface NWArchiveReader:NSObject
+ (nullable NSArray<NWArchiveMember *> *)extract:(NSURL *)url into:(NSURL *)directory error:(NSError **)error;
+ (nullable NSArray<NWArchiveMember *> *)extract:(NSURL *)url into:(NSURL *)directory progress:(nullable NSProgress *)progress error:(NSError **)error;
@end
NS_ASSUME_NONNULL_END

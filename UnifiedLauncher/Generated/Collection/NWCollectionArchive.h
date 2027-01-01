#import <Foundation/Foundation.h>
NS_ASSUME_NONNULL_BEGIN
@interface NWCollectionArchiveMember:NSObject
@property(nonatomic,readonly,nullable) NSURL *temporaryURL;
@property(nonatomic,readonly) NSString *name;
@end
@interface NWCollectionArchiveReader:NSObject
+ (nullable NSArray<NWCollectionArchiveMember *> *)extract:(NSURL *)url into:(NSURL *)directory error:(NSError **)error;
@end
NS_ASSUME_NONNULL_END

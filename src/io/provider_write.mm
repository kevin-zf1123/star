#import <Foundation/Foundation.h>
#include "../canvas/raster/native_storage.hpp"
#include <exception>

namespace retas::storage_detail {
namespace {
[[noreturn]] void provider_error(const std::filesystem::path& path, NSError* error) {
    NSError* underlying = error.userInfo[NSUnderlyingErrorKey];
    if ([underlying.domain isEqualToString:NSPOSIXErrorDomain])
        error = underlying;
    auto code = std::make_error_code(std::errc::io_error);
    if ([error.domain isEqualToString:NSPOSIXErrorDomain])
        code = std::error_code(int(error.code), std::generic_category());
    else if (error.code == NSFileReadNoPermissionError || error.code == NSFileWriteNoPermissionError)
        code = std::make_error_code(std::errc::permission_denied);
    else if (error.code == NSFileWriteOutOfSpaceError)
        code = std::make_error_code(std::errc::no_space_on_device);
    throw std::filesystem::filesystem_error("File provider", path, code);
}
}  // namespace
// A document picker can grant access to a single item without granting
// permission to create an arbitrary sibling. Stage on the item's volume.
static bool replace_item(const std::filesystem::path& path, std::span<const std::uint8_t> bytes,
                         const std::filesystem::path* archive, const std::function<void()>& validate) {
    @autoreleasepool {
        if (!path.is_absolute())
            return false;
        NSURL* target = [NSURL fileURLWithFileSystemRepresentation:path.c_str() isDirectory:NO relativeToURL:nil];
        NSString* home = [NSHomeDirectory().stringByStandardizingPath stringByAppendingString:@"/"];
        if (!archive && [target.path.stringByStandardizingPath hasPrefix:home])
            return false;
        NSFileManager* manager = NSFileManager.defaultManager;
        NSError* error = nil;
        NSURL* dir = [manager URLForDirectory:NSItemReplacementDirectory
                                     inDomain:NSUserDomainMask
                            appropriateForURL:target
                                       create:YES
                                        error:&error];
        if (!dir)
            provider_error(path, error);
        struct Cleanup {
            NSURL* dir;
            ~Cleanup() { [NSFileManager.defaultManager removeItemAtURL:dir error:nil]; }
        } cleanup{dir};
        NSURL* staged = [dir URLByAppendingPathComponent:target.lastPathComponent];
        if (archive) {
            NSURL* source = [NSURL fileURLWithFileSystemRepresentation:archive->c_str()
                                                           isDirectory:NO
                                                         relativeToURL:nil];
            if (![manager copyItemAtURL:source toURL:staged error:&error] || ![manager contentsEqualAtPath:source.path
                                                                                                   andPath:staged.path])
                provider_error(path, error);
        } else {
            NSData* payload = [NSData dataWithBytesNoCopy:const_cast<std::uint8_t*>(bytes.data())
                                                   length:bytes.size()
                                             freeWhenDone:NO];
            if (![payload writeToURL:staged options:NSDataWritingWithoutOverwriting error:&error])
                provider_error(path, error);
            NSData* check = [NSData dataWithContentsOfURL:staged options:NSDataReadingMappedIfSafe error:&error];
            if (![check isEqualToData:payload])
                provider_error(path, error);
        }
        NSFileCoordinator* coordinator = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
        __block std::exception_ptr failed;
        __block bool written = false;
        [coordinator
            coordinateWritingItemAtURL:target
                               options:NSFileCoordinatorWritingForReplacing
                                 error:&error
                            byAccessor:^(NSURL* coordinated) {
                              try {
                                  if (![coordinated.URLByStandardizingPath isEqual:target.URLByStandardizingPath])
                                      throw std::runtime_error("The original file has moved. Save a separate copy.");
                                  validate();
                                  NSError* replacement = nil;
                                  if (![manager replaceItemAtURL:coordinated
                                                   withItemAtURL:staged
                                                  backupItemName:nil
                                                         options:0
                                                resultingItemURL:nil
                                                           error:&replacement])
                                      provider_error(path, replacement);
                                  written = true;
                              } catch (...) {
                                  failed = std::current_exception();
                              }
                            }];
        if (failed)
            std::rethrow_exception(failed);
        if (!written)
            provider_error(path, error);
        return true;
    }
}
bool write_provider_document(const std::filesystem::path& path, std::span<const std::uint8_t> bytes,
                             const std::function<void()>& validate) {
    return replace_item(path, bytes, nullptr, validate);
}
void replace_provider_archive(const std::filesystem::path& path, const std::filesystem::path& prepared,
                              const std::function<void()>& validate) {
    if (!replace_item(path, {}, &prepared, validate))
        throw std::invalid_argument("save.invalidTarget");
}
}  // namespace retas::storage_detail

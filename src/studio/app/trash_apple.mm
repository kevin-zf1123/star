#include "../paths.hpp"
#import <Foundation/Foundation.h>

namespace retas::studio {
bool trash_file(const fs::path& path) noexcept {
    @autoreleasepool {
        std::error_code ec;
        const bool folder = fs::is_directory(path, ec);
        if (ec)
            return false;
        auto* url = [NSURL fileURLWithFileSystemRepresentation:path.c_str() isDirectory:folder relativeToURL:nil];
        return url && [[NSFileManager defaultManager] trashItemAtURL:url resultingItemURL:nil error:nil];
    }
}
}  // namespace retas::studio

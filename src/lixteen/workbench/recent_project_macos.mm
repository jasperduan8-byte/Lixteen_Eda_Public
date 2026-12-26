#import <Foundation/Foundation.h>

#include <string>

namespace lixteen::workbench::detail
{
bool MoveFileToMacTrash(const std::string& aUtf8Path, std::string& aOutError)
{
    @autoreleasepool
    {
        NSString* nsPath = [NSString stringWithUTF8String:aUtf8Path.c_str()];
        if (!nsPath || [nsPath length] == 0)
        {
            aOutError = "无效的工程文件路径。";
            return false;
        }
        NSURL* fileUrl = [NSURL fileURLWithPath:nsPath isDirectory:NO];
        if (!fileUrl)
        {
            aOutError = "无法构造 macOS 文件路径 URL。";
            return false;
        }
        NSURL*   trashedUrl = nil;
        NSError* nsErr      = nil;
        BOOL ok = [[NSFileManager defaultManager] trashItemAtURL:fileUrl
                                                resultingItemURL:&trashedUrl
                                                           error:&nsErr];
        if (!ok || !trashedUrl)
        {
            if (nsErr && [nsErr localizedDescription])
            {
                aOutError = std::string([[nsErr localizedDescription] UTF8String]);
            }
            else
            {
                aOutError = "未能将文件移到废纸篓，请核对工程目录与废纸篓状态。";
            }
            return false;
        }
        return true;
    }
}
} // namespace lixteen::workbench::detail

#include "print.hpp"
#import <Foundation/Foundation.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#else
#import <AppKit/AppKit.h>
#import <PDFKit/PDFKit.h>
#endif
namespace retas::studio::print {
bool present(const Book& book) {
    @autoreleasepool {
        auto bytes = book.pdf();
        NSData* payload = [NSData dataWithBytes:bytes.data() length:bytes.size()];
#if TARGET_OS_IPHONE
        if (![UIPrintInteractionController isPrintingAvailable] ||
            ![UIPrintInteractionController canPrintData:payload])
            return false;
        UIView* view = nil;
        for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
            if (scene.activationState != UISceneActivationStateForegroundActive ||
                ![scene isKindOfClass:UIWindowScene.class])
                continue;
            auto* host = (UIWindowScene*)scene;
            view = host.keyWindow.rootViewController.view;
            if (view)
                break;
        }
        if (!view)
            return false;
        auto* panel = UIPrintInteractionController.sharedPrintController;
        panel.printingItem = payload;
        panel.showsNumberOfCopies = YES;
        UIPrintInfo* info = [UIPrintInfo printInfo];
        info.outputType = UIPrintInfoOutputGeneral;
        info.orientation =
            book.width > book.height ? UIPrintInfoOrientationLandscape : UIPrintInfoOrientationPortrait;
        panel.printInfo = info;
        auto rect = CGRectMake(CGRectGetMidX(view.bounds), CGRectGetMidY(view.bounds), 1, 1);
        return [panel presentFromRect:rect inView:view animated:YES completionHandler:nil];
#else
        auto* source = [[PDFDocument alloc] initWithData:payload];
        if (!source || !source.pageCount)
            return false;
        NSPrintInfo* info = [NSPrintInfo.sharedPrintInfo copy];
        info.paperSize = NSMakeSize(book.width, book.height);
        info.orientation = book.width > book.height ? NSPaperOrientationLandscape : NSPaperOrientationPortrait;
        info.topMargin = info.bottomMargin = info.leftMargin = info.rightMargin = 0;
        NSPrintOperation* print = [source printOperationForPrintInfo:info
                                                         scalingMode:kPDFPrintPageScaleNone
                                                          autoRotate:NO];
        if (!print)
            return false;
        print.showsPrintPanel = YES;
        print.showsProgressPanel = YES;
        [print runOperation];
        return true;
#endif
    }
}
} // namespace retas::studio::print

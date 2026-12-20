#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>
#import <PhotosUI/PHPicker.h>
#include "Pictures.h"
#include <QPointer>

// PHPicker grants access only to the chosen item. Decode within the provider
// callback because its temporary file is removed as soon as the callback returns.
static QImage readPhoto(NSURL *url) {
    if (!url) return {};
    CGImageSourceRef source = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
    if (!source) return {};
    NSDictionary *options = @{
        (__bridge NSString *)kCGImageSourceCreateThumbnailFromImageAlways: @YES,
        (__bridge NSString *)kCGImageSourceCreateThumbnailWithTransform: @YES,
        (__bridge NSString *)kCGImageSourceThumbnailMaxPixelSize: @4096
    };
    CGImageRef photo = CGImageSourceCreateThumbnailAtIndex(source, 0, (__bridge CFDictionaryRef)options);
    CFRelease(source);
    if (!photo) return {};
    const size_t width = CGImageGetWidth(photo), height = CGImageGetHeight(photo);
    QImage image(int(width), int(height), QImage::Format_RGBA8888_Premultiplied);
    CGColorSpaceRef color = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = image.isNull() ? nullptr :
        CGBitmapContextCreate(image.bits(), width, height, 8, image.bytesPerLine(), color,
                              CGBitmapInfo(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big);
    if (context) {
        CGContextSetBlendMode(context, kCGBlendModeCopy);
        CGContextDrawImage(context, CGRectMake(0, 0, width, height), photo);
        CGContextRelease(context);
    } else image = {};
    CGColorSpaceRelease(color);
    CGImageRelease(photo);
    return image;
}

API_AVAILABLE(macos(13.0))
@interface StudioPhotoDelegate : NSObject <PHPickerViewControllerDelegate>
@property(nonatomic, copy) void (^deliver)(const QImage &);
@end

@implementation StudioPhotoDelegate
- (void)picker:(PHPickerViewController *)picker didFinishPicking:(NSArray<PHPickerResult *> *)results {
    NSWindow *sheet = picker.view.window;
    auto deliver = self.deliver;
    [sheet.sheetParent endSheet:sheet];
    NSItemProvider *provider = results.firstObject.itemProvider;
    if (!provider) return;
    [provider loadFileRepresentationForTypeIdentifier:@"public.image" completionHandler:^(NSURL *url, NSError *) {
        const auto image = readPhoto(url);
        dispatch_async(dispatch_get_main_queue(), ^{ deliver(image); });
    }];
}
@end

bool Pictures::supportsPhotos() const {
    if (@available(macOS 13.0, *)) return true;
    return false;
}

void Pictures::choosePhoto() {
    if (@available(macOS 13.0, *)) {
        NSWindow *window = NSApp.keyWindow ?: NSApp.mainWindow;
        if (!window || window.attachedSheet) return;
        PHPickerConfiguration *config = [[PHPickerConfiguration alloc] init];
        config.selectionLimit = 1;
        config.filter = PHPickerFilter.imagesFilter;
        PHPickerViewController *picker = [[PHPickerViewController alloc] initWithConfiguration:config];
        StudioPhotoDelegate *delegate = [StudioPhotoDelegate new];
        QPointer<Pictures> owner(this);
        delegate.deliver = ^(const QImage &image) {
            if (owner) owner->importReference(image);
        };
        picker.delegate = delegate;
        NSWindow *sheet = [NSWindow windowWithContentViewController:picker];
        [sheet setContentSize:NSMakeSize(MIN(820, window.frame.size.width - 60),
                                         MIN(580, window.frame.size.height - 80))];
        // The picker has a weak delegate. Retain it for the lifetime of the sheet.
        [window beginSheet:sheet completionHandler:^(NSModalResponse) { delegate.deliver = nil; }];
    }
}

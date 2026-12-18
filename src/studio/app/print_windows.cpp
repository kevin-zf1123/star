#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include "print.hpp"
#include <algorithm>
#include <cmath>
namespace retas::studio::print {
namespace {
struct Dialog {
    PRINTDLGW data{sizeof(PRINTDLGW)};
    ~Dialog() {
        if (data.hDC)
            DeleteDC(data.hDC);
        if (data.hDevMode)
            GlobalFree(data.hDevMode);
        if (data.hDevNames)
            GlobalFree(data.hDevNames);
    }
};
} // namespace
bool present(const Book& book) {
    Dialog d;
    auto& settings = d.data;
    settings.hwndOwner = GetActiveWindow();
    settings.Flags = PD_RETURNDC | PD_NOSELECTION | PD_USEDEVMODECOPIESANDCOLLATE | PD_HIDEPRINTTOFILE;
    settings.nFromPage = settings.nMinPage = 1;
    settings.nMaxPage = settings.nToPage = WORD(std::min<std::size_t>(USHRT_MAX, book.pages.size()));
    settings.nCopies = 1;
    if (!PrintDlgW(&settings))
        return !CommDlgExtendedError();
    auto device = settings.hDC;
    DOCINFOW info{sizeof(DOCINFOW)};
    info.lpszDocName = L"STAR";
    if (StartDocW(device, &info) <= 0)
        return false;
    auto fail = [&] {
        AbortDoc(device);
        return false;
    };
    try {
        auto first = (settings.Flags & PD_PAGENUMS) ? std::size_t(settings.nFromPage - 1) : 0;
        auto last = (settings.Flags & PD_PAGENUMS) ? std::min<std::size_t>(settings.nToPage, book.pages.size())
                                                   : book.pages.size();
        const auto pw = GetDeviceCaps(device, PHYSICALWIDTH), ph = GetDeviceCaps(device, PHYSICALHEIGHT);
        const auto dpi_x = GetDeviceCaps(device, LOGPIXELSX), dpi_y = GetDeviceCaps(device, LOGPIXELSY);
        if (!dpi_x || !dpi_y)
            return fail();
        const double scale = std::min({1., 72. * pw / (dpi_x * book.width), 72. * ph / (dpi_y * book.height)});
        for (auto page = first; page < last; ++page) {
            auto& p = book.pages.at(page);
            const auto pixels = p.rgb();
            std::vector<std::uint32_t> dib(pixels.size() / 3);
            for (std::size_t i = 0; i < dib.size(); ++i)
                dib[i] =
                    std::uint32_t(pixels[3 * i]) << 16 | std::uint32_t(pixels[3 * i + 1]) << 8 | pixels[3 * i + 2];
            BITMAPINFO bitmap{};
            auto& b = bitmap.bmiHeader;
            b.biSize = sizeof(b);
            b.biWidth = p.width;
            b.biHeight = -p.height;
            b.biPlanes = 1;
            b.biBitCount = 32;
            b.biCompression = BI_RGB;
            double w = p.w * scale * dpi_x / 72., h = p.h * scale * dpi_y / 72.;
            if (w > INT_MAX || h > INT_MAX || StartPage(device) <= 0)
                return fail();
            SetStretchBltMode(device, HALFTONE);
            SetBrushOrgEx(device, 0, 0, nullptr);
            int x = int(std::round((pw - w) / 2)) - GetDeviceCaps(device, PHYSICALOFFSETX);
            int y = int(std::round((ph - h) / 2)) - GetDeviceCaps(device, PHYSICALOFFSETY);
            auto result = StretchDIBits(device,
                                        x,
                                        y,
                                        int(std::round(w)),
                                        int(std::round(h)),
                                        0,
                                        0,
                                        p.width,
                                        p.height,
                                        dib.data(),
                                        &bitmap,
                                        DIB_RGB_COLORS,
                                        SRCCOPY);
            if (!result || result == int(GDI_ERROR) || EndPage(device) <= 0)
                return fail();
        }
        return EndDoc(device) > 0;
    } catch (...) {
        AbortDoc(device);
        throw;
    }
}
} // namespace retas::studio::print

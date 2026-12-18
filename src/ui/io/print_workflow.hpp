#pragma once
#include "retas/document.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/score.hpp"
#include <QImage>
#include <QPrinter>
class QWidget;
class QSettings;
namespace paintman {
struct CelPrintSettings {
    int size_type{1},position_type{1};
    std::vector<std::uint32_t> excluded_families;
    bool operator==(const CelPrintSettings&) const=default;
};
struct ScorePrintSettings {
    int three_seconds{},all_frames{};
    bool operator==(const ScorePrintSettings&) const=default;
};
ScorePrintSettings load_score_print_settings(QSettings&);
void store_score_print_settings(QSettings&,const ScorePrintSettings&);
int score_print_page_count(const retas::ScoreData&,const ScorePrintSettings&);
QImage score_print_image(const retas::ScoreData&,int page,const ScorePrintSettings&,QSize output_size={});
CelPrintSettings load_cel_print_settings(QSettings&);
void store_cel_print_settings(QSettings&,const CelPrintSettings&);
QImage cel_print_image(const retas::DocumentData&,const CelPrintSettings&,QSize output_size={});
QImage cel_print_image(const retas::DocumentData&,const CelPrintSettings&,QSize output_size,retas::CelPrintPlaneMode);
void draw_print_frames(QImage& cache,const retas::DocumentData&,QSize document_size);
QRect cel_print_target(QRect page,QSize image,double document_dpi,double printer_dpi,const CelPrintSettings&);
// Application owns a single instance; documents never own printer state.
class PrintWorkflow {
    QPrinter printer_{QPrinter::HighResolution};
    void copy_to(QPrinter&) const;
    void adopt(const QPrinter&);
public:
    void page_setup(QWidget*);
    void edit_cel_settings(QWidget*);
    bool print_cel(QWidget*,const retas::DocumentData&,const QString& title);
    void edit_score_settings(QWidget*);
    bool print_score(QWidget*,const retas::ScoreData&,const QString& title);
    // Same renderer/spool path as FILE_PRINT, also usable with a PDF device.
    static bool render(QPrinter&,const retas::DocumentData&,const CelPrintSettings&,const QString& title);
    static bool render_score(QPrinter&,const retas::ScoreData&,const ScorePrintSettings&,const QString& title,int first_page=1,int last_page=0);
    const QPrinter& printer() const noexcept {return printer_;}
};
}

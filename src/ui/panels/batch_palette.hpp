#pragma once
#include "retas/batch_set_archive.hpp"
#include <QWidget>
#include <QStringList>
#include <functional>
class QListWidget;
class QTableWidget;
class QSplitter;
class QLabel;
namespace paintman {
class BatchPalette final : public QWidget {
    QListWidget *lists_,*steps_;
    QSplitter* splitter_;
    QLabel* status_;
    QTableWidget* fill_rows_{};
    retas::ConsecutiveFillItem* current_fill();
    void show_fill_rows();
    retas::BatchSet set_;
    retas::NativeBatchSetDefaults defaults_;
    bool loaded_{},dirty_{};
    int next_kind_{8};
    void load();
    void show_steps();
    void new_list();
    void add_step();
    void edit_step();
    void run_files();
    std::optional<retas::BatchItemSlot> edit_item(retas::BatchItemSlot);
    void run();
protected:
    void showEvent(QShowEvent*)override;
public:
    retas::BatchSetRuntime runtime();
    std::function<retas::FillSettings()> bucket_settings;
    std::function<void(const retas::BatchSet&,std::size_t)> apply_current;
    std::function<QStringList()> sequence_paths;
    std::function<QString()> current_path;
    std::function<QStringList()> pending_documents;
    std::function<void(const QString&)> saved_frame;
    explicit BatchPalette(QWidget*);
    void save();
    bool record_fill_point(int x,int y,std::uint64_t color);
};
}

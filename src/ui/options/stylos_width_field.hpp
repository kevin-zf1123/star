#pragma once
#include "retas/viewport.hpp"
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QSignalBlocker>
#include <cmath>

namespace paintman {
#ifdef Q_OS_MACOS
inline constexpr auto width_field_platform=retas::StylosInputPlatform::MacI386;
#else
inline constexpr auto width_field_platform=retas::StylosInputPlatform::Win32;
#endif

// Win32's option dialog sends EN_CHANGE on SetWindowText. Carbon's display
// setter and its value-commit handler are separate. Raw PFF readers use neither.
class StylosWidthField : public QDoubleSpinBox {
    bool stylos_{},typing_{};
    int shown_digits_{1};
    retas::StylosInputPlatform host_{width_field_platform};
    QString number_text() const {
        auto text=lineEdit()->text();
        if(!suffix().isEmpty()&&text.endsWith(suffix()))text.chop(suffix().size());
        return text.trimmed();
    }
protected:
    QString textFromValue(double v) const override {
        if(!stylos_)return QDoubleSpinBox::textFromValue(v);
        if(typing_){
            const auto typed=number_text();bool valid=false;
            if(locale().toDouble(typed,&valid)==v&&valid)return typed;
        }
        return locale().toString(v,'f',shown_digits_);
    }
    QValidator::State validate(QString& text,int& position) const override {
        if(stylos_&&host_==retas::StylosInputPlatform::Win32){
            const auto count=text.size()-(text.endsWith(suffix())?suffix().size():0);
            if(count>6+shown_digits_)return QValidator::Invalid;
        }
        return QDoubleSpinBox::validate(text,position);
    }
    void keyPressEvent(QKeyEvent* event) override {
        if(stylos_&&!event->text().isEmpty())typing_=true;
        QDoubleSpinBox::keyPressEvent(event);
    }
    void stepBy(int steps) override {
        typing_=false;
        if(!stylos_||host_!=retas::StylosInputPlatform::Win32){
            QDoubleSpinBox::stepBy(steps);
            return;
        }
        const double previous=value();
        {
            const QSignalBlocker blocker(this);
            QDoubleSpinBox::stepBy(steps);
            bind(value(),true);
        }
        if(previous!=value())emit valueChanged(value());
    }
public:
    using QDoubleSpinBox::QDoubleSpinBox;
    void configure(bool stylos,retas::StylosInputPlatform host,int digits,double minimum,double maximum){
        const QSignalBlocker blocker(this);
        stylos_=stylos;host_=host;shown_digits_=digits;typing_=false;
        // Keep any legal typed extra digits until the next option refresh.
        setDecimals(stylos?8:digits);setRange(minimum,maximum);setSingleStep(digits==2?.01:.1);
        setKeyboardTracking(!stylos||host==retas::StylosInputPlatform::Win32);
    }
    double bind(double raw,bool active_metric){
        const QSignalBlocker blocker(this);typing_=false;
        if(stylos_&&host_==retas::StylosInputPlatform::Win32&&active_metric&&std::isfinite(raw)){
            bool ok=false;const auto displayed=locale().toDouble(locale().toString(raw,'f',shown_digits_),&ok);
            if(ok&&displayed>=minimum()&&displayed<=maximum())raw=displayed;
        }
        setValue(raw);
        lineEdit()->setText(prefix()+textFromValue(value())+suffix());
        return raw;
    }
    bool bind_setting(double& setting,bool active){
        if(!std::isfinite(setting))return false;
        const double formatted=bind(setting,active);
        if(formatted==setting)return false;
        setting=formatted;return true;
    }

};
}

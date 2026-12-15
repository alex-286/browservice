#include "quality_selector.hpp"

#include "globals.hpp"
#include "key.hpp"
#include "timeout.hpp"

namespace browservice {

QualitySelector::QualitySelector(CKey,
    weak_ptr<WidgetParent> widgetParent,
    weak_ptr<QualitySelectorEventHandler> eventHandler,
    vector<string> labels,
    size_t choiceIdx
)
    : Widget(widgetParent)
{
    REQUIRE_UI_THREAD();
    REQUIRE(!labels.empty());
    REQUIRE(choiceIdx < labels.size());

    eventHandler_ = eventHandler;

    longMouseRepeatTimeout_ = Timeout::create(500);
    // With steps of ten there are only about a dozen choices: repeat slowly enough to stop on one.
    shortMouseRepeatTimeout_ = Timeout::create(200);

    labels_ = move(labels);
    choiceIdx_ = choiceIdx;

    hasFocus_ = false;
    upKeyPressed_ = false;
    downKeyPressed_ = false;
    upButtonPressed_ = false;
    downButtonPressed_ = false;
    
    // Initialization is completed in afterConstruct_
}

void QualitySelector::onTextFieldSubmitted(string text) {
    REQUIRE_UI_THREAD();
    setQuality_(move(text));
}

void QualitySelector::onTextFieldLostFocusAfterEdit() {
    REQUIRE_UI_THREAD();
    setQuality_(textField_->text());
}

void QualitySelector::onTextFieldUDKeyDown(bool down) {
    REQUIRE_UI_THREAD();
    widgetKeyDownEvent_(down ? keys::Down : keys::Up);
}

void QualitySelector::onTextFieldUDKeyUp(bool down) {
    REQUIRE_UI_THREAD();
    widgetKeyUpEvent_(down ? keys::Down : keys::Up);
}

void QualitySelector::onTextFieldWheelEvent(int delta) {
    REQUIRE_UI_THREAD();

    if(delta != 0 && (hasFocus_ || textField_->hasFocus())) {
        changeQuality_(delta > 0 ? 1 : -1);
    }
}

void QualitySelector::afterConstruct_(shared_ptr<QualitySelector> self) {
    textField_ = TextField::create(self, self);
    updateTextField_();
}

void QualitySelector::setQuality_(string qualityStr) {
    for(size_t i = 0; i < labels_.size(); ++i) {
        if(labels_[i] == qualityStr) {
            setQuality_(i);
            return;
        }
    }
    auto reduce = [&](const string& str) {
        string ret;
        for(char c : str) {
            if(c == ' ') continue;
            ret.push_back(tolower((unsigned char)c));
        }
        return ret;
    };
    qualityStr = reduce(qualityStr);
    for(size_t i = 0; i < labels_.size(); ++i) {
        if(reduce(labels_[i]) == qualityStr) {
            setQuality_(i);
            return;
        }
    }
    updateTextField_();
}

void QualitySelector::setQuality_(size_t choiceIdx) {
    REQUIRE(choiceIdx < labels_.size());

    if(choiceIdx != choiceIdx_) {
        choiceIdx_ = choiceIdx;
        postTask(
            eventHandler_,
            &QualitySelectorEventHandler::onQualityChanged,
            choiceIdx
        );
        signalViewDirty_();
    }

    updateTextField_();
}

namespace {

// True for a label that is a number but not a multiple of ten (such as "75").
bool isBetweenSteps(const string& label) {
    if(label.empty()) return false;
    int value = 0;
    for(char c : label) {
        if(c < '0' || c > '9') return false;
        value = 10 * value + (c - '0');
    }
    return value % 10 != 0;
}

}

// The arrows, the mouse wheel and the Up and Down keys go through the numbers in steps of ten
// (10, 20, ..., 100, then the labels after them, such as PNG): one JPEG quality looks like the
// next, and with single steps the labels after the numbers took dozens of clicks. Any number can
// still be typed; from such a number a step goes to the next multiple of ten.
void QualitySelector::changeQuality_(int d) {
    size_t idx = choiceIdx_;
    for(int step = 0; step < (d > 0 ? d : -d); ++step) {
        do {
            if(d > 0) {
                if(idx + 1 >= labels_.size()) break;
                ++idx;
            } else {
                if(idx == 0) break;
                --idx;
            }
        } while(
            isBetweenSteps(labels_[idx]) &&
            idx != 0 &&
            idx + 1 != labels_.size()
        );
    }
    setQuality_(idx);
}

void QualitySelector::updateTextField_() {
    REQUIRE(choiceIdx_ < labels_.size());
    textField_->setText(labels_[choiceIdx_]);
}

void QualitySelector::mouseRepeat_(int direction, bool first) {
    REQUIRE_UI_THREAD();

    changeQuality_(direction);

    weak_ptr<QualitySelector> selfWeak = shared_from_this();
    (first ? longMouseRepeatTimeout_ : shortMouseRepeatTimeout_)->set(
        [direction, selfWeak]() {
            if(shared_ptr<QualitySelector> self = selfWeak.lock()) {
                self->mouseRepeat_(direction, false);
            }
        }
    );
}

void QualitySelector::widgetViewportUpdated_() {
    REQUIRE_UI_THREAD();

    ImageSlice viewport = getViewport();
    textField_->setViewport(viewport.subRect(4, Width - 19, 2, Height - 4));
}

void QualitySelector::widgetRender_() {
    REQUIRE_UI_THREAD();

    ImageSlice viewport = getViewport();

    // Frame
    viewport.fill(0, Width - 1, 0, 1, 128);
    viewport.fill(0, 1, 1, Height - 1, 128);
    viewport.fill(0, Width, Height - 1, Height, 255);
    viewport.fill(Width - 1, Width, 0, Height - 1, 255);
    viewport.fill(1, Width - 2, 1, 2, 0);
    viewport.fill(1, 2, 2, Height - 2, 0);
    viewport.fill(1, Width - 1, Height - 2, Height - 1, 192);
    viewport.fill(Width - 2, Width - 1, 1, Height - 2, 192);

    // Text field background
    viewport.fill(2, Width - 17, 2, Height - 2, 255);

    // Buttons
    auto drawButton = [&](int startY, bool up, bool pressed, bool enabled) {
        if(!enabled) {
            pressed = false;
        }

        int startX = Width - 17;
        int endX = Width - 2;
        int endY = startY + 9;
        
        viewport.fill(startX, endX - 1, startY, startY + 1, pressed ? 128 : 192);
        viewport.fill(startX, startX + 1, startY + 1, endY - 1, pressed ? 128 : 192);
        viewport.fill(startX, endX, endY - 1, endY, pressed ? 255 : 0);
        viewport.fill(endX - 1, endX, startY, endY - 1, pressed ? 255 : 0);
        viewport.fill(startX + 1, endX - 2, startY + 1, startY + 2, pressed ? 0 : 255);
        viewport.fill(startX + 1, startX + 2, startY + 2, endY - 2, pressed ? 0 : 255);
        viewport.fill(startX + 1, endX - 1, endY - 2, endY - 1, pressed ? 192 : 128);
        viewport.fill(endX - 2, endX - 1, startY + 1, endY - 2, pressed ? 192 : 128);

        viewport.fill(startX + 2, endX - 2, startY + 2, endY - 2, 192);

        int arrowX = (startX + endX) / 2 + (int)pressed;
        int arrowY = startY + 4 + (int)pressed;
        int dy = up ? -1 : 1;
        if(!enabled) {
            viewport.fill(arrowX + 1, arrowX + 2, arrowY + 1 + dy, arrowY + 2 + dy, 255);
            viewport.fill(arrowX, arrowX + 3, arrowY + 1, arrowY + 2, 255);
            viewport.fill(arrowX - 1, arrowX + 4, arrowY + 1 - dy, arrowY + 2 - dy, 255);
        }
        viewport.fill(arrowX, arrowX + 1, arrowY + dy, arrowY + 1 + dy, enabled ? 0 : 128);
        viewport.fill(arrowX - 1, arrowX + 2, arrowY, arrowY + 1, enabled ? 0 : 128);
        viewport.fill(arrowX - 2, arrowX + 3, arrowY - dy, arrowY + 1 - dy, enabled ? 0 : 128);
    };
    drawButton(2, true, upKeyPressed_ || upButtonPressed_, choiceIdx_ < labels_.size() - 1);
    drawButton(11, false, downKeyPressed_ || downButtonPressed_, choiceIdx_ > (size_t)0);
}

vector<shared_ptr<Widget>> QualitySelector::widgetListChildren_() {
    REQUIRE_UI_THREAD();
    return {textField_};
}

void QualitySelector::widgetMouseDownEvent_(int x, int y, int button) {
    REQUIRE_UI_THREAD();

    if(button == 0 && x >= Width - 17 && x <= Width - 2 && y >= 2 && y < 20) {
        longMouseRepeatTimeout_->clear(false);
        shortMouseRepeatTimeout_->clear(false);
        downButtonPressed_ = false;
        upButtonPressed_ = false;

        int direction;
        if(y < 11) {
            upButtonPressed_ = true;
            direction = 1;
        } else {
            downButtonPressed_ = true;
            direction = -1;
        }
        mouseRepeat_(direction, true);
        signalViewDirty_();
    }
}

void QualitySelector::widgetMouseUpEvent_(int x, int y, int button) {
    REQUIRE_UI_THREAD();

    if(button == 0) {
        longMouseRepeatTimeout_->clear(false);
        shortMouseRepeatTimeout_->clear(false);
        downButtonPressed_ = false;
        upButtonPressed_ = false;
        signalViewDirty_();
    }
}

void QualitySelector::widgetMouseWheelEvent_(int x, int y, int delta) {
    REQUIRE_UI_THREAD();

    if(delta != 0 && (hasFocus_ || textField_->hasFocus())) {
        changeQuality_(delta > 0 ? 1 : -1);
    }
}

void QualitySelector::widgetKeyDownEvent_(int key) {
    REQUIRE_UI_THREAD();

    if(key == keys::Down || key == keys::Up) {
        downKeyPressed_ = key == keys::Down;
        upKeyPressed_ = key == keys::Up;

        changeQuality_(key == keys::Down ? -1 : 1);
        signalViewDirty_();
    }
}

void QualitySelector::widgetKeyUpEvent_(int key) {
    REQUIRE_UI_THREAD();

    if(key == keys::Down || key == keys::Up) {
        downKeyPressed_ = false;
        upKeyPressed_ = false;
        signalViewDirty_();
    }
}

void QualitySelector::widgetGainFocusEvent_(int x, int y) {
    REQUIRE_UI_THREAD();
    hasFocus_ = true;
}

void QualitySelector::widgetLoseFocusEvent_() {
    REQUIRE_UI_THREAD();
    hasFocus_ = false;
}

}

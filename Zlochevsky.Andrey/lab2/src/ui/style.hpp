#pragma once

inline constexpr auto stylesheet = R"(
    QWidget { color: #e8eee8; }
    QWidget#game { background: #17211e; }
    QLabel#title { font-size: 30px; font-weight: bold; color: #f3f6f1; }
    QLabel#heading { font-size: 18px; font-weight: bold; }
    QLabel#caption { color: #b6c8bf; }
    QLabel#metric { font-size: 24px; font-weight: bold; color: #f3f6f1; }
    QFrame#panel { background: #22312c; border: 1px solid #41564c; border-radius: 9px; }
    QPushButton, QSpinBox {
        background: #293c33; border: 1px solid #587367; border-radius: 5px;
        min-height: 34px; padding: 1px 12px;
    }
    QPushButton:hover { background: #365044; }
    QPushButton:pressed { background: #172b22; }
    QPushButton:focus, QSpinBox:focus { border: 1px solid #c9e78f; }
    QPushButton#primary {
        background: #c9e78f; border-color: #c9e78f; color: #182312; font-weight: bold;
    }
    QPushButton#primary:hover { background: #def4b0; }
    QPushButton#primary:pressed { background: #aed870; }
    QPushButton#primary:disabled, QPushButton:disabled, QSpinBox:disabled {
        background: #263630; border-color: #41564c; color: #a4b5ac;
    }
    QProgressBar { background: #17211e; border: 0; border-radius: 3px; }
    QProgressBar::chunk { background: #c9e78f; border-radius: 3px; }
    QTableWidget {
        background: #22312c; alternate-background-color: #273832;
        border: 1px solid #41564c; border-radius: 7px;
    }
    QHeaderView::section {
        background: #293c33; color: #d7e5dc; padding: 6px 10px;
        border: 0; border-bottom: 1px solid #41564c; font-weight: bold;
    }
)";

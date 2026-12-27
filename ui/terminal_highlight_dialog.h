// SPDX-License-Identifier: MIT
#pragma once
#include "ui/terminal_highlight.h"
#include <QDialog>
#include <memory>

namespace rd {
// Edits a private copy; callers only receive committed rules after valid OK.
class TerminalHighlightDialog final : public QDialog {
    Q_OBJECT
  public:
    explicit TerminalHighlightDialog(const HighlightRules &rules, QWidget *parent = nullptr);
    ~TerminalHighlightDialog() override;
    HighlightRules rules() const;
  public slots:
    void accept() override;
  private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};
} // namespace rd

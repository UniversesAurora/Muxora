// SPDX-License-Identifier: MIT
#pragma once

#include "settings/setting_description.hpp"
#include <window_system/content_options.hpp>
#include <window_system/dialog_request.hpp>
#include <window_system/quick_workspace.hpp>
#include <QObject>
#include <QQuickItem>
#include <QVariantList>
#include <qqmlintegration.h>

namespace window_system {
class WindowManager;
}

namespace window_system::quick {

// The state of the settings page, from presentation-free descriptions: its
// pages, the sections of the one shown, each setting's value and whether it
// can be changed, what a search finds, and the way back.
class SettingsPageModel final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by the Quick workspace")
    // {id, title, symbol, color}
    Q_PROPERTY(QVariantList pages READ pages NOTIFY pagesChanged)
    Q_PROPERTY(int current READ current NOTIFY currentChanged) // An index in `pages`.
    // Of the current page: {title, description, settings}, those as describe()
    // makes them. `setting` in them is the index in `values` and `editable`.
    Q_PROPERTY(QVariantList sections READ sections NOTIFY sectionsChanged)
    Q_PROPERTY(QVariantList values READ values NOTIFY valuesChanged)
    Q_PROPERTY(QVariantList editable READ editable NOTIFY valuesChanged)
    // {setting, title, place}
    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY currentChanged)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY currentChanged)
public:
    using OpenDialog = std::function<void(DialogRequest)>;
    SettingsPageModel(QVector<SettingCategory> categories, QVector<SettingDescription> settings, OpenDialog openDialog,
                      QObject* parent = nullptr);

    QVariantList pages() const;
    int current() const { return current_; }
    QVariantList sections() const { return sections_; }
    QVariantList values() const { return values_; }
    QVariantList editable() const { return editable_; }
    QVariantList results() const { return results_; }
    bool canGoBack() const { return at_ > 0; }
    bool canGoForward() const { return at_ + 1 < visited_.size(); }

    void setSettings(QVector<SettingDescription> settings);
    void setContent(QVector<SettingCategory> categories, QVector<SettingDescription> settings);
    [[nodiscard]] const QVector<SettingCategory>& categories() const { return parts_; }
    void setRefreshScope(std::function<void(bool active)> scope) { refreshScope_ = std::move(scope); }

    Q_INVOKABLE void open(int page);
    // Opens the page of a setting and has the view point it out.
    Q_INVOKABLE void reveal(int setting);
    Q_INVOKABLE void goBack();
    Q_INVOKABLE void goForward();
    // Fills `results` with the settings that have every word of the query in
    // their title, description, ID, page or section; with none for no query.
    Q_INVOKABLE void search(const QString& query);

    // A control's value for one setting, by its index in the settings.
    Q_INVOKABLE void write(int setting, const QVariant& value);
    Q_INVOKABLE void run(int setting); // An action.
    // Opens the text of a JSON setting in a dialog.
    Q_INVOKABLE void edit(int setting);
    Q_INVOKABLE bool isDefault(int setting) const;
    Q_INVOKABLE void reset(int setting);
    Q_INVOKABLE void copyId(int setting) const;
    Q_INVOKABLE void arrange(QQuickItem* item) const; // As arrangeItems().
    // Reads every setting again, after a change made elsewhere.
    Q_INVOKABLE void refresh();

signals:
    void pagesChanged();
    void currentChanged();
    void sectionsChanged();
    void valuesChanged();
    void resultsChanged();
    void revealed(int setting);

private:
    QVector<SettingCategory> pages_, parts_; // Parts: with the page itself, for what is in none of its sections.
    QVector<SettingDescription> settings_;
    OpenDialog openDialog_;
    std::function<void(bool active)> refreshScope_;
    QVariantList sections_, values_, editable_, results_;
    QString query_;
    int current_ = -1;
    QVector<int> visited_; // Pages, in the order seen.
    int at_ = -1;          // In `visited_`.

    void buildSections();
    void show(int page);
    int pageOf(const SettingDescription& setting) const;
};

// The built-in settings page as Quick content, or none for other types.
[[nodiscard]] QQuickItem* createSettingsContent(WindowManager& manager, const TabOptions& options, PaneId pane);
// A per-content settings page sharing the same view and controls.
[[nodiscard]] ContentSettingsPage createContentSettingsContent(WindowManager& manager, PaneId pane, ContentSettingsOptions options);

} // namespace window_system::quick

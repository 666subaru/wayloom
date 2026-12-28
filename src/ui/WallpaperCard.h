#pragma once

#include "core/WallpaperItem.h"

#include <QPixmap>
#include <QVariantAnimation>
#include <QWidget>

namespace wayloom {

class WallpaperCard : public QWidget {
    Q_OBJECT

public:
    explicit WallpaperCard(const WallpaperItem &item, bool favorite, int tileSize = 172, QWidget *parent = nullptr);

    const WallpaperItem &item() const { return m_item; }
    void setSelected(bool selected);
    void setFavorite(bool favorite);
    void setHotkeyText(const QString &hotkeyText);

Q_SIGNALS:
    void clicked(const WallpaperItem &item);
    void doubleClicked(const WallpaperItem &item);
    void addToPlaylistRequested(const WallpaperItem &item);
    void toggleFavoriteRequested(const WallpaperItem &item);
    void assignHotkeyRequested(const WallpaperItem &item);
    void clearHotkeyRequested(const WallpaperItem &item);
    void openFolderRequested(const WallpaperItem &item);
    void openInWorkshopRequested(const WallpaperItem &item);
    void findRelatedRequested(const WallpaperItem &item);
    void playInWindowRequested(const WallpaperItem &item);
    void cardSizeChanged(int sizeMode);
    void ageRatingOverrideRequested(const WallpaperItem &item, int ratingOverride); // -1=reset, else AgeRating int

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    WallpaperItem m_item;
    QPixmap m_cover;
    bool m_selected = false;
    bool m_hovered = false;
    bool m_favorite = false;
    QString m_hotkeyText;

    qreal m_hoverProg = 0.0;
    qreal m_pressProg = 0.0;
    QVariantAnimation *m_hoverAnim = nullptr;
    QVariantAnimation *m_pressAnim = nullptr;
};

} // namespace wayloom

/*
    SPDX-License-Identifier: GPL-2.0-or-later

    Added in December 2026 for the NixOS fork; see README.md, "This fork".
*/

#pragma once

#include <QImage>
#include <QObject>
#include <QSizeF>

#include <chrono>
#include <memory>
#include <unordered_map>

namespace KWin
{
class EffectWindow;
class ImageItem;
}

namespace Snow
{

class Catcher;
struct Settings;

/**
 * The Caps of windows and Panels, each one part of its window's own scene -- an
 * item on top of the window's -- rather than painted over it. So whatever
 * transforms a window takes its snow along: Wobbly Windows bends it, Magic Lamp
 * folds it away, a desktop switch slides it across, Overview shrinks it.
 *
 * KWin draws these items whether or not the effect paints, so a Cap that should
 * not show has to be taken off rather than just not drawn.
 */
class CapItems : public QObject
{
public:
    explicit CapItems(QObject *parent = nullptr);
    ~CapItems() override;

    /** Start a pass over every Cap that should show, each given to show(). */
    void beginPass();
    /** Show @a catcher's Cap on its window, redrawing it if it visibly changed. */
    void show(const Catcher &catcher, const Settings &settings);
    /**
     * Take off the Caps not shown in this pass, except those of windows still
     * closing, which stay to fade or shrink away with them.
     */
    void endPass();

    /** Take every Cap off: none of the snow is being drawn. */
    void clear();

private:
    struct Cap {
        std::unique_ptr<KWin::ImageItem> item;
        /** Of the Catcher and its output, as last drawn. */
        QSizeF size;
        qreal scale = 0;
        /** How far above the Catcher the image starts. */
        qreal rise = 0;
        /** Of everything the image was drawn from. */
        size_t signature = 0;
        std::chrono::steady_clock::time_point drawn;
        bool shown = false;
    };

    void remove(KWin::EffectWindow *window);

    std::unordered_map<KWin::EffectWindow *, Cap> m_caps;
    const QImage m_profile;
};

} // namespace Snow

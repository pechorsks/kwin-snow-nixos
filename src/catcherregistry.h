/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later

    Changed in December 2026 for the NixOS fork; see README.md, "This fork".
*/

#pragma once

#include "kwincompat.h"

#include "catcher.h"
#include "settings.h"

#include <QList>
#include <QObject>
#include <QString>

#include <memory>
#include <optional>
#include <unordered_map>

namespace KWin
{
class EffectWindow;
}

namespace Snow
{

/**
 * Which surfaces can catch snow right now, and for how long.
 *
 * The registry owns every Catcher and keeps the set in step with KWin: windows
 * and Panels appear and disappear with their EffectWindow, the ground appears
 * and disappears with its output, and a Catcher follows its window across
 * outputs. Because a Snowline hangs off a Catcher, Catcher lifetime *is*
 * Snowline lifetime (ADR-0001) -- which is why the rules for what is a Catcher
 * live in one place rather than being re-decided at paint time.
 *
 * Nothing here paints anything, and the only simulation it drives is the one
 * nothing else can reach: the Snowlines hang off Catchers, so settling them is
 * the registry's to do.
 */
class CatcherRegistry : public QObject
{
    Q_OBJECT

public:
    explicit CatcherRegistry(QObject *parent = nullptr);
    ~CatcherRegistry() override;

    /**
     * Every live Catcher, in paint order: the grounds first, then windows and
     * Panels bottom-to-top in KWin's stacking order. For the log, and for the
     * per-output list below; hit testing uses that one.
     */
    QList<Catcher *> catchers() const;

    /**
     * The Catchers the Flakes of @a output can land on, in paint order: that
     * output's ground first, then windows and Panels bottom-to-top in KWin's
     * stacking order. Hit testing walks this back to front (spec: Model).
     *
     * Per output because a landing line is a line in *global* coordinates, and
     * the outputs are laid out in the same global space: a surface that is
     * nowhere near this output can still lie straight across it. The ground of
     * a monitor standing above this one is exactly that -- a line along its
     * bottom edge, which is this output's top edge -- and left in, it catches
     * every Flake of this output in the first pixel row, so that the snow here
     * disappears while the monitor above goes on snowing (catchesOver).
     *
     * A window is still offered to every output its top edge crosses, so one
     * straddling two monitors side by side catches over the whole of that edge
     * and each output's Flakes land on the part of it in front of them; the
     * Columns outside an output are simply never hit, because a Flake never
     * leaves the output it belongs to.
     */
    QList<Catcher *> catchersFor(KWinOutput *output) const;

    /** The Catcher for @a window, or nullptr when that window catches nothing. */
    Catcher *catcherFor(KWin::EffectWindow *window) const;

    /** The ground Catcher of @a output, or nullptr when the output is gone. */
    Catcher *ground(KWinOutput *output) const;

    /**
     * Whether one window covers all of @a output with no Panel showing over
     * it: a fullscreen game or video, or a maximised window on a monitor with
     * no Panel. No snow is moved or drawn on such a monitor.
     */
    static bool isOutputCovered(const KWinOutput *output);

    /**
     * Settle every Catcher on @a output for @a delta seconds -- relaxation and
     * melt, once per frame of that output -- and return the snow the windows
     * among them shed by being moved quickly in that time (Catcher::shed), for
     * that output's Snowfall.
     *
     * Per output rather than over everything, because a frame is per output: a
     * Catcher belongs to exactly one of them, so this settles each Snowline
     * exactly once however many outputs are drawing.
     */
    QList<ShedSnow> settle(KWinOutput *output, qreal delta, const Settings &settings);

    /**
     * Clear every Snowline there is, grounds included: the season has ended or
     * begun (SnowEffect::suspensionChanged). The Catchers stay, and go on
     * following their windows.
     */
    void clearSnow();

private:
    /**
     * Every live Catcher whose surface the Flakes of @a output can land on, in
     * paint order, or every one of them when @a output is nullptr.
     *
     * The one walk over the world, because the two questions above are the same
     * walk with and without a filter -- and because the walk is also where each
     * Catcher is asked once a frame whether anybody can see it.
     */
    QList<Catcher *> collect(const KWinOutput *output) const;

    void addOutput(KWinOutput *output);
    void removeOutput(KWinOutput *output);
    void outputGeometryChanged(KWinOutput *output);

    void trackWindow(KWin::EffectWindow *window);
    void forgetWindow(KWin::EffectWindow *window);
    /** Bring @a window's Catcher, if it should have one, in step with KWin. */
    void refreshWindow(KWin::EffectWindow *window);
    void refreshAllWindows();

    /** Every Catcher and its Snowline, one per line. */
    QString describeAll() const;
    void logCatchers(const QString &reason);

    /**
     * Whether @a catcher's surface is one the Flakes of @a output can land on:
     * a landing line on this output, or this output's own ground.
     *
     * The ground is asked by identity rather than by geometry because a ground
     * line sits exactly on the edge between two stacked outputs, where no
     * arithmetic can tell whose it is. Everything else is asked by geometry,
     * because a window belongs to whichever outputs it lies over rather than to
     * the one KWin happens to call its screen.
     */
    static bool catchesOver(const Catcher *catcher, const KWinOutput *output);

    /**
     * Whether @a window is off screen right now: hidden, fully transparent,
     * minimised, put away by show desktop, or on a virtual desktop or an
     * activity that is not the current one. Pushed into its Catcher once a frame by collect().
     */
    static bool isConcealed(const KWin::EffectWindow *window);

    /**
     * Follow the hints panelGeometry() reads off a Panel's surface: a Panel
     * that docks or floats moves inside a window whose geometry stays put, so
     * there is no geometry signal to notice it by.
     */
    void watchPanelSurface(KWin::EffectWindow *window);

    /** The catching surface of @a window, in global logical pixels. */
    static QRectF catchingGeometry(const KWin::EffectWindow *window, CatcherClass catcherClass);
    static QRectF panelGeometry(const KWin::EffectWindow *window);

    /**
     * Conceal those of @a below -- Catchers under a window at @a cover in the
     * stacking order -- whose top edge that window hides on @a monitor. Undone
     * by the next walk unless it is still so.
     */
    static void concealUnder(const QList<Catcher *> &below, const QRectF &cover, const QRectF &monitor);

    /**
     * Whether @a window could hide the snow of a monitor: an ordinary window
     * on screen, not the desktop, a Panel, a popup or one of KWin's own.
     */
    static bool canCover(const KWin::EffectWindow *window);

    /**
     * Whether @a window covers its monitor: all of it, or all a maximised
     * window gets of it.
     */
    static bool coversItsMonitor(const KWin::EffectWindow *window);

    static std::optional<CatcherClass> classify(const KWin::EffectWindow *window);
    static bool isTopEdgePanel(const QRectF &frameGeometry, const QRectF &outputGeometry);
    static QRectF groundGeometry(const KWinOutput *output);

    std::unordered_map<KWinOutput *, std::unique_ptr<Catcher>> m_grounds;
    std::unordered_map<KWin::EffectWindow *, std::unique_ptr<Catcher>> m_windowCatchers;

    /**
     * The context object of each Panel's surface connections. A surface can
     * outlive both its window and this registry, so the connections have to go
     * with whichever of those goes first.
     */
    std::unordered_map<KWin::EffectWindow *, std::unique_ptr<QObject>> m_surfaceWatches;
};

} // namespace Snow

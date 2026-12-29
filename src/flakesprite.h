/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later

    Changed in December 2026 for the NixOS fork; see README.md, "This fork".
*/

#pragma once

#include "flake.h"
#include "settings.h"

#include <QImage>
#include <QRectF>

namespace Snow
{

/**
 * How much finer than its design size a sprite image is rendered.
 *
 * A sprite is drawn at up to about 21 logical pixels across, against a design
 * size of 32 (blob) and 48 (crystal). On an output at scale 2 that is 42 device
 * pixels, which would magnify the blob; rendering the image at twice its design
 * size covers that without anyone having to re-render a texture when a window
 * crosses to a display with a different scale factor. At scale 1 it is several
 * times too large instead, which is what the painter's mipmaps are for.
 */
inline constexpr int s_spriteSupersample = 2;

/**
 * The `realistic` style's atlas, a row per distance (far to near) and a design
 * per column, so that the whole Snowfall is drawn from one texture.
 */
inline constexpr int s_atlasTiers = 4;
inline constexpr int s_atlasVariants = 4;
/** The side of a cell in pixels, and the clear margin round each design. */
inline constexpr int s_atlasCell = 128;
inline constexpr int s_atlasMargin = 16;

/**
 * Where one Flake's sprite goes and how strongly it is drawn.
 *
 * Pure geometry, so that "how big is a near Flake against a far one" is
 * something a unit test answers rather than something that needs a compositor
 * and a pair of eyes -- the same split that keeps Snowfall free of KWin. What
 * turns this into pixels is FlakePainter.
 */
struct FlakeSprite
{
    /** The side of the square the sprite image fills, in logical pixels. */
    qreal size = 0;

    /** 0 (invisible) to 1 (full strength). */
    qreal opacity = 0;

    /** Radians. `crystal` and `realistic` turn; the other styles draw upright. */
    qreal rotation = 0;

    /**
     * Radians about the screen's X and Y axes: `crystal` with `tumbleFlakes`
     * on, and the near crystals of `realistic`, which flutter a little.
     */
    qreal tiltX = 0;
    qreal tiltY = 0;

    /** `realistic` only: the atlas row and column this Flake is drawn from. */
    int tier = 0;
    int variant = 0;
};

/**
 * Where and how strongly @a flake is drawn under @a style, tumbling in three
 * dimensions if @a tumble and the style is `crystal`.
 */
FlakeSprite spriteFor(const Flake &flake, FlakeStyle style, bool tumble = false);

/**
 * The opacity of a Flake at depth @a z under @a style.
 *
 * Split out of spriteFor() because the painter batches the `depth` style into a
 * handful of depth planes and needs the opacity of a plane rather than of a
 * Flake; see FlakePainter.
 */
qreal flakeOpacity(qreal z, FlakeStyle style);

/** The `realistic` atlas row of a Flake at depth @a z, 0 far to s_atlasTiers - 1 near. */
int flakeTier(qreal z);

/** The `realistic` atlas column of @a flake, the same for the whole of its fall. */
int flakeVariant(const Flake &flake);

/** The images a Flake can be drawn from. */
enum class SpriteShape {
    Blob,
    Crystal,
    /** The crystal with fewer, thicker strokes, for when it is drawn small. */
    SmallCrystal,
    /** The `realistic` style's atlas of every design, atlasImage(). */
    Atlas,
};

/**
 * Which image a Flake under @a style is drawn from when its sprite is
 * @a deviceSize device pixels across.
 *
 * Device pixels, not logical ones: what decides whether a crystal's branches
 * can be told apart is how many pixels there are to draw them with, so an
 * output at scale 2 keeps the detailed crystal for Flakes that an output at
 * scale 1 has to simplify.
 *
 * @a deviceSize is the FlakeSprite's size, which follows from the Flake's
 * radius and not from its angle or tilt. Neither the radius nor the output
 * changes during a fall, so a Flake keeps one shape all the way down.
 */
SpriteShape shapeFor(qreal deviceSize, FlakeStyle style);

/**
 * The soft radial-falloff Flake of the `blob` and `depth` styles, rendered at
 * @a supersample times its design size.
 *
 * Premultiplied ARGB, transparent at the edges, so it can be drawn as a plain
 * quad with no shape of its own.
 */
QImage blobSpriteImage(int supersample = s_spriteSupersample);

/**
 * The procedural six-point Flake of the `crystal` style, rendered at
 * @a supersample times its design size.
 *
 * Six arms with two pairs of branches each, drawn once and then turned per
 * Flake at paint time -- which is the whole reason it is a sprite and not
 * geometry: the shape never changes, only its angle does.
 */
QImage crystalSpriteImage(int supersample = s_spriteSupersample);

/**
 * The `crystal` Flake for small drawn sizes, rendered at @a supersample times
 * its design size.
 *
 * The same six arms reaching equally far, in an image of the same extent, so
 * the two are interchangeable at any size -- but with thicker strokes and one
 * pair of branches an arm. At the ten or so device pixels a crystal gets on an
 * output at scale 1, the strokes of the detailed one are half a pixel wide:
 * sampled properly, they come out as a grey smudge.
 */
QImage smallCrystalSpriteImage(int supersample = s_spriteSupersample);

/**
 * The `realistic` style's designs: soft faint points far away, irregular clumps
 * closer, then six-armed crystals and, nearest, four kinds of detailed
 * dendrite. Each has its distance's opacity and a faint blue-grey halo, so a
 * white Flake stays visible over a light window. Premultiplied ARGB,
 * s_atlasVariants cells across and s_atlasTiers down.
 */
QImage atlasImage();

/** Where cell (@a tier, @a variant) is in atlasImage(), 0..1 both ways. */
QRectF atlasCell(int tier, int variant);

/** The image of @a shape, at the resolution the painter uploads it in. */
QImage spriteImage(SpriteShape shape);

/**
 * How many mipmap levels the texture of @a shape gets, the full-size one
 * included.
 *
 * Fewer than would fit for the crystals. A mipmapping filter reads the levels
 * nearest the drawn size, and one no larger than that has to be stretched and
 * turned onto the pixel grid, which blurs strokes a pixel wide. Without the
 * coarse levels it reads from a finer one instead: sharp, and still not so fine
 * that whole strokes fall between the samples.
 */
int spriteMipLevels(SpriteShape shape);

} // namespace Snow

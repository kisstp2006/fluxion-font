// SPDX-License-Identifier: MIT OR Apache-2.0

//! `GSUB`: the rules that turn a run of glyphs into other glyphs.
//!
//! Read here for one job, and it is the job an emoji font gives it: a family
//! is a man, a joiner, a woman, a joiner and a girl, five characters drawn as
//! one picture; a flag is two regional letters drawn as one; a thumb with a
//! skin tone after it is a different thumb. The font says all of that in its
//! `ccmp` feature, as substitutions - and without them every emoji sequence
//! falls apart into its pieces.
//!
//! What is read: single, multiple and ligature substitution, the three forms
//! of contextual and of chained contextual substitution, and the extension
//! wrapper any of them can sit in. Alternates and the reverse chain are not
//! applied, and a lookup's flags - which glyphs it steps over - are not read,
//! because no emoji font sets them. This is not a shaping engine for Arabic or
//! Devanagari; it is enough to put an emoji sequence back together.


/// A short run of glyphs, being substituted in place. Short because what is
/// substituted is one cluster - an emoji sequence - and never a paragraph.
/// Applied by `Font.substitute`.
pub const Glyphs = extern struct {
    items: [capacity]u16 = undefined,
    len: usize = 0,

    pub const capacity = 64;

    pub fn slice(self: *const Glyphs) []const u16 {
        return self.items[0..self.len];
    }

    /// Add one at the end. False when there is no room, and nothing changes.
    pub fn append(self: *Glyphs, glyph: u16) bool {
        if (self.len == capacity) return false;
        self.items[self.len] = glyph;
        self.len += 1;
        return true;
    }
};

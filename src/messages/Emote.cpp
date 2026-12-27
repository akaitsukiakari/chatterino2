// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "messages/Emote.hpp"

#include "common/Literals.hpp"

#include <QJsonObject>

#include <algorithm>
#include <array>
#include <unordered_map>
#include <utility>

namespace chatterino {

using namespace literals;

bool operator==(const Emote &a, const Emote &b)
{
    return std::tie(a.homePage, a.name, a.tooltip, a.images, a.modifierFlags,
                    a.modifierPlacement, a.modifierSource) ==
           std::tie(b.homePage, b.name, b.tooltip, b.images, b.modifierFlags,
                    b.modifierPlacement, b.modifierSource);
}

bool operator!=(const Emote &a, const Emote &b)
{
    return !(a == b);
}

QJsonObject Emote::toJson() const
{
    QJsonObject obj{
        {"name"_L1, this->name.string},
        {"images"_L1, this->images.toJson()},
        {"tooltip"_L1, this->tooltip.string},
    };
    if (!this->homePage.string.isEmpty())
    {
        obj["homePage"_L1] = this->homePage.string;
    }
    if (this->zeroWidth)
    {
        obj["zeroWidth"_L1] = this->zeroWidth;
    }
    if (!this->id.string.isEmpty())
    {
        obj["id"_L1] = this->id.string;
    }
    if (!this->author.string.isEmpty())
    {
        obj["author"_L1] = this->author.string;
    }
    if (this->baseName)
    {
        obj["baseName"_L1] = this->baseName->string;
    }

    return obj;
}

QStringList Emote::modifierEffects() const
{
    using namespace emote_modifiers;

    static const std::array<std::pair<uint32_t, QString>, 17> names{{
        {WIDE | BTTV_WIDE, u"wide"_s},
        {FLIP_X, u"flip horizontally"_s},
        {FLIP_Y, u"flip vertically"_s},
        {ROTATE_LEFT, u"rotate left"_s},
        {ROTATE_RIGHT | ROTATE_90, u"rotate right"_s},
        {ZERO_SPACE, u"no space before"_s},
        {CURSED, u"cursed"_s},
        {PARTY, u"party colors"_s},
        {RAINBOW, u"rainbow colors"_s},
        {HYPER_RED, u"hyper red"_s},
        {SHAKE | BTTV_SHAKE, u"shake"_s},
        {SPIN, u"spin"_s},
        {SLIDE, u"slide"_s},
        {APPEAR, u"arrive"_s},
        {LEAVE, u"leave"_s},
        {JAM, u"jam"_s},
        {BOUNCE, u"bounce"_s},
    }};

    QStringList effects;
    if (this->modifierPlacement == EmoteModifierPlacement::None)
    {
        return effects;
    }
    for (const auto &[flags, name] : names)
    {
        if ((this->modifierFlags & flags) != 0)
        {
            effects.append(name);
        }
    }
    return effects;
}

bool Emote::matchesModifierEffect(QStringView query) const
{
    // Anything shorter would match too much
    if (query.size() < 3 ||
        this->modifierPlacement == EmoteModifierPlacement::None)
    {
        return false;
    }

    auto words = this->modifierEffects().join(' ').split(' ');
    words.append({u"effects"_s, u"modifiers"_s});
    return std::ranges::any_of(words, [&](const QString &word) {
        return word.startsWith(query, Qt::CaseInsensitive);
    });
}

EmotePtr cachedOrMakeEmotePtr(Emote &&emote, const EmoteMap &cache)
{
    // reuse old shared_ptr if nothing changed
    auto it = cache.find(emote.name);
    if (it != cache.end() && *it->second == emote)
    {
        return it->second;
    }

    return std::make_shared<Emote>(std::move(emote));
}

EmotePtr cachedOrMakeEmotePtr(
    Emote &&emote,
    std::unordered_map<EmoteId, std::weak_ptr<const Emote>> &cache,
    std::mutex &mutex, const EmoteId &id)
{
    std::lock_guard<std::mutex> guard(mutex);

    auto shared = cache[id].lock();
    if (shared && *shared == emote)
    {
        // reuse old shared_ptr if nothing changed
        return shared;
    }
    else
    {
        shared = std::make_shared<Emote>(std::move(emote));
        cache[id] = shared;
        return shared;
    }
}

EmoteMap::const_iterator EmoteMap::findEmote(const QString &emoteNameHint,
                                             const QString &emoteID) const
{
    auto it = this->end();
    if (!emoteNameHint.isEmpty())
    {
        it = this->find(EmoteName{emoteNameHint});
    }

    if (it == this->end() || it->second->id.string != emoteID)
    {
        it = std::find_if(this->begin(), this->end(),
                          [emoteID](const auto entry) {
                              return entry.second->id.string == emoteID;
                          });
    }
    return it;
}

}  // namespace chatterino

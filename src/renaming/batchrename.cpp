/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "batchrename.h"

#include <QHash>
#include <QMimeDatabase>

namespace BatchRename
{
/** The name up to its extension, and the extension without the dot. */
static std::pair<QString, QString> split(const QString &name, bool isFolder)
{
    if (isFolder) {
        return {name, QString()};
    }
    // "tar.gz" stays together; a type which is not known ends at the last dot
    qsizetype length = QMimeDatabase().suffixForFileName(name).size();
    if (length == 0) {
        const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
        length = dot > 0 ? name.size() - dot - 1 : 0;
    }
    // known as one type or not, ".tar.something" is one extension
    const qsizetype tar = name.lastIndexOf(QLatin1String(".tar."), -1, Qt::CaseInsensitive);
    if (tar > 0 && tar == name.size() - length - 5) {
        length += 4;
    }
    const qsizetype dot = name.size() - length - 1;
    if (length == 0 || dot <= 0) { // ".bashrc" is all name
        return {name, QString()};
    }
    return {name.left(dot), name.mid(dot + 1)};
}

static QString replaced(const Rules &rules, QString text)
{
    if (rules.search.isEmpty()) {
        return text;
    }
    QString pattern = rules.regex ? rules.search : QRegularExpression::escape(rules.search);
    const QRegularExpression expression(pattern,
                                        rules.matchCase ? QRegularExpression::UseUnicodePropertiesOption
                                                        : QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::CaseInsensitiveOption);
    if (!expression.isValid()) {
        return text;
    }
    qsizetype from = 0;
    while (from <= text.size()) {
        const QRegularExpressionMatch match = expression.match(text, from);
        if (!match.hasMatch()) {
            break;
        }
        QString with = rules.replacement;
        if (rules.regex) {
            // $1 and \1 are the groups; put in one pass, so that what a group holds is left alone
            static const QRegularExpression group(QStringLiteral("[$\\\\]([0-9])"));
            QString expanded;
            qsizetype done = 0;
            for (auto it = group.globalMatch(rules.replacement); it.hasNext();) {
                const QRegularExpressionMatch g = it.next();
                expanded += rules.replacement.mid(done, g.capturedStart() - done) + match.captured(g.captured(1).toInt());
                done = g.capturedEnd();
            }
            with = expanded + rules.replacement.mid(done);
        }
        text.replace(match.capturedStart(), match.capturedLength(), with);
        if (!rules.allMatches) {
            break;
        }
        from = match.capturedStart() + with.size();
        if (match.capturedLength() == 0) {
            ++from; // or the same empty match would be found again
        }
    }
    return text;
}

static QString recased(Case letters, const QString &text)
{
    switch (letters) {
    case Case::Keep:
        return text;
    case Case::Lower:
        return text.toLower();
    case Case::Upper:
        return text.toUpper();
    case Case::FirstLetter:
    case Case::Title:
        break;
    }
    QString result = text.toLower();
    bool first = true;
    for (QChar &c : result) {
        if (first && c.isLetter()) {
            c = c.toUpper();
            if (letters == Case::FirstLetter) {
                break;
            }
        }
        first = !c.isLetterOrNumber() && c != QLatin1Char('\'');
    }
    return result;
}

QString newName(const Rules &rules, const QString &name, bool isFolder, int index)
{
    auto [stem, extension] = split(name, isFolder);
    if (!rules.newName.isEmpty()) {
        stem = rules.newName;
    }
    if (rules.scope == Scope::Name) {
        stem = recased(rules.letters, replaced(rules, stem));
    } else if (rules.scope == Scope::Extension) {
        if (!extension.isEmpty()) {
            extension = recased(rules.letters, replaced(rules, extension));
        }
    } else {
        QString whole = extension.isEmpty() ? stem : stem + QLatin1Char('.') + extension;
        whole = recased(rules.letters, replaced(rules, whole));
        std::tie(stem, extension) = split(whole, isFolder);
    }
    stem = rules.prefix + stem + rules.suffix;
    if (rules.number) {
        const QString number = QStringLiteral("%1").arg(rules.start + qint64(index) * rules.step, rules.digits, 10, QLatin1Char('0'));
        stem = rules.numberInFront ? QString(number + QLatin1Char(' ') + stem) : QString(stem + QLatin1Char(' ') + number);
    }
    return extension.isEmpty() ? stem : stem + QLatin1Char('.') + extension;
}

Plan plan(const QList<Entry> &entries, const QSet<QString> &existing)
{
    Plan result;
    result.problems.fill(Problem::None, entries.size());
    const auto at = [](const QString &folder, const QString &name) {
        return QString(folder + QLatin1Char('/') + name);
    };

    QHash<QString, int> targets; // how many end up under each name
    for (const Entry &entry : entries) {
        ++targets[at(entry.folder, entry.to)];
    }
    QHash<QString, int> waiting; // the names which are still to be given up
    for (int i = 0; i < entries.size(); ++i) {
        const Entry &e = entries.at(i);
        if (e.to == e.from) {
            result.problems[i] = Problem::Unchanged;
        } else if (e.to.isEmpty() || e.to == QLatin1String(".") || e.to == QLatin1String("..") || e.to.contains(QLatin1Char('/')) || e.to.contains(QChar(0))
                   || e.to.toUtf8().size() > 255) {
            result.problems[i] = Problem::Invalid;
        } else if (targets.value(at(e.folder, e.to)) > 1) {
            result.problems[i] = Problem::Twice;
        } else {
            waiting.insert(at(e.folder, e.from), i);
        }
    }
    for (int i = 0; i < entries.size(); ++i) {
        const Entry &e = entries.at(i);
        const QString target = at(e.folder, e.to);
        if (result.problems.at(i) == Problem::None && existing.contains(target) && !waiting.contains(target)) {
            result.problems[i] = Problem::Exists;
        }
    }

    // Take those whose new name is free, which frees their old one for the next
    for (int i = 0; i < entries.size(); ++i) {
        if (result.problems.at(i) != Problem::None) {
            continue;
        }
        QList<int> chain;
        int next = i;
        while (next >= 0 && result.problems.at(next) == Problem::None && !result.order.contains(next) && !chain.contains(next)) {
            chain.prepend(next);
            next = waiting.value(at(entries.at(next).folder, entries.at(next).to), -1);
        }
        if (next >= 0 && chain.contains(next)) {
            for (const int in : std::as_const(chain)) {
                result.problems[in] = Problem::Circle;
            }
        } else if (next >= 0 && result.problems.at(next) != Problem::None) {
            for (const int in : std::as_const(chain)) {
                result.problems[in] = Problem::Exists; // the one in the way stays
            }
        } else {
            result.order += chain;
        }
    }
    for (const Problem problem : std::as_const(result.problems)) {
        result.possible = result.possible && (problem == Problem::None || problem == Problem::Unchanged);
    }
    result.possible = result.possible && !result.order.isEmpty();
    return result;
}
}

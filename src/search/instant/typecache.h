/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QHash>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QSet>
#include <QString>

namespace Search
{
/**
 * Answers a question about the type a file has going by its name. Asking the MIME database
 * takes long with hundreds of thousands of files, and the answer is the same for all names
 * with the same ending, so it is asked once for each ending. Names which the database knows
 * by more than their ending ("meson.build", "README*") are asked about one by one.
 */
template<typename Question>
class TypeCache
{
public:
    explicit TypeCache(Question question)
        : m_question(question)
    {
        QStringList others;
        const auto types = QMimeDatabase().allMimeTypes();
        for (const QMimeType &type : types) {
            const QStringList patterns = type.globPatterns();
            for (const QString &pattern : patterns) {
                const QStringView ending = QStringView(pattern).sliced(qMin(2, pattern.size()));
                const bool isEnding = pattern.startsWith(QLatin1String("*.")) && !ending.contains(u'*') && !ending.contains(u'?') && !ending.contains(u'[');
                if (!isEnding) {
                    others.append(QRegularExpression::wildcardToRegularExpression(pattern, QRegularExpression::UnanchoredWildcardConversion));
                } else if (ending.contains(u'.')) {
                    m_longEndings.insert(ending.toString().toLower());
                }
            }
        }
        if (!others.isEmpty()) {
            m_byWholeName.setPattern(QRegularExpression::anchoredPattern(others.join(u'|')));
            m_byWholeName.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
        }
    }

    bool operator()(const QString &name)
    {
        qsizetype dot = name.lastIndexOf(u'.');
        if (dot < 0 || (!m_byWholeName.pattern().isEmpty() && m_byWholeName.match(name).hasMatch())) {
            return ask(name);
        }
        // "tar.gz" is another type than "gz": the longest ending known counts
        for (qsizetype i = name.indexOf(u'.'); i >= 0 && i < dot; i = name.indexOf(u'.', i + 1)) {
            if (m_longEndings.contains(name.sliced(i + 1).toLower())) {
                dot = i;
                break;
            }
        }
        if (dot == 0) {
            return ask(name); // ".mp4" is a hidden file without an ending
        }
        const QString ending = name.sliced(dot); // as written: "*.C" and "*.c" differ
        auto known = m_answers.constFind(ending);
        if (known == m_answers.constEnd()) {
            known = m_answers.insert(ending, ask(QLatin1Char('x') + ending));
        }
        return *known;
    }

private:
    bool ask(const QString &name) const
    {
        return m_question(QMimeDatabase().mimeTypeForFile(name, QMimeDatabase::MatchExtension).name());
    }

    Question m_question;
    QSet<QString> m_longEndings;
    QRegularExpression m_byWholeName;
    QHash<QString, bool> m_answers;
};
}

#pragma once

#include <QList>
#include <QRegularExpression>
#include <QString>

namespace markwell {

QRegularExpression searchExpression(const QString &text, bool caseSensitive, bool wholeWord, bool regex);

/// The matches of `expression` in `text`, leaving out empty ones.
QList<QRegularExpressionMatch> searchMatches(const QRegularExpression &expression, const QString &text);

/// What replaces `match`: `replacement` itself, or with `regex` its "\1" … "\9"
/// standing for what the groups captured.
QString replacementFor(const QRegularExpressionMatch &match, const QString &replacement, bool regex);

/// `text` with each of `matches`, which are in order, replaced.
QString replaceMatches(QString text, const QList<QRegularExpressionMatch> &matches, const QString &replacement,
                       bool regex);

} // namespace markwell

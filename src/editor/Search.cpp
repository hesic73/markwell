#include "Search.h"

namespace markwell {

QRegularExpression searchExpression(const QString &text, bool caseSensitive, bool wholeWord, bool regex)
{
    QString pattern = regex ? text : QRegularExpression::escape(text);
    if (wholeWord)
        pattern = QStringLiteral("\\b(?:%1)\\b").arg(pattern);
    return QRegularExpression(pattern, caseSensitive ? QRegularExpression::NoPatternOption
                                                     : QRegularExpression::CaseInsensitiveOption);
}

QList<QRegularExpressionMatch> searchMatches(const QRegularExpression &expression, const QString &text)
{
    QList<QRegularExpressionMatch> out;
    if (expression.pattern().isEmpty() || !expression.isValid())
        return out;
    QRegularExpressionMatchIterator it = expression.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        if (match.capturedLength() > 0)
            out.append(match);
    }
    return out;
}

QString replacementFor(const QRegularExpressionMatch &match, const QString &replacement, bool regex)
{
    if (!regex)
        return replacement;
    QString out;
    for (qsizetype i = 0; i < replacement.size(); ++i) {
        const QChar c = replacement.at(i);
        if (c == QLatin1Char('\\') && i + 1 < replacement.size() && replacement.at(i + 1).isDigit()) {
            out += match.captured(replacement.at(i + 1).digitValue());
            ++i;
        } else {
            out += c;
        }
    }
    return out;
}

QString replaceMatches(QString text, const QList<QRegularExpressionMatch> &matches, const QString &replacement,
                       bool regex)
{
    for (qsizetype i = matches.size() - 1; i >= 0; --i)
        text.replace(matches[i].capturedStart(), matches[i].capturedLength(),
                     replacementFor(matches[i], replacement, regex));
    return text;
}

} // namespace markwell

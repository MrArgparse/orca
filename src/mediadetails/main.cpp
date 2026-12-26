/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/*
 * orca-files-metadata: reads the media details of files for Orca's columns. It is a program of
 * its own so that a damaged file which upsets a reader, or a share which stops answering, does
 * not take the window with it.
 *
 * In: one percent-encoded path to a line. Out, for each: the length, then a QDataStream of the
 * same path and the properties found.
 */
#include <KFileMetaData/ExtractorCollection>
#include <KFileMetaData/SimpleExtractionResult>

#include <QCoreApplication>
#include <QDataStream>
#include <QFile>
#include <QIODevice>
#include <QMimeDatabase>

#include <cstdio>
#include <iostream>
#include <string>

#include <unistd.h>

int main(int argc, char **argv)
{
    // Libraries reading the files may print things; those must not land among the answers
    const int out = dup(STDOUT_FILENO);
    dup2(STDERR_FILENO, STDOUT_FILENO);
    FILE *answers = fdopen(out, "wb");

    QCoreApplication app(argc, argv);
    KFileMetaData::ExtractorCollection extractors;
    const QMimeDatabase mimeTypes;

    std::string line;
    while (std::getline(std::cin, line)) {
        const QByteArray encoded = QByteArray::fromStdString(line);
        const QString path = QFile::decodeName(QByteArray::fromPercentEncoding(encoded));
        const QString mimeType = mimeTypes.mimeTypeForFile(path, QMimeDatabase::MatchExtension).name();

        KFileMetaData::SimpleExtractionResult result(path, mimeType, KFileMetaData::ExtractionResult::ExtractMetaData);
        const auto readers = extractors.fetchExtractors(mimeType);
        for (KFileMetaData::Extractor *reader : readers) {
            reader->extract(&result);
        }

        QByteArray answer;
        QDataStream stream(&answer, QIODevice::WriteOnly);
        stream.setVersion(QDataStream::Qt_6_0);
        const auto properties = result.properties();
        stream << encoded << quint32(properties.size());
        for (auto it = properties.constBegin(); it != properties.constEnd(); ++it) {
            stream << qint32(it.key()) << it.value();
        }

        const quint32 length = answer.size();
        fwrite(&length, sizeof(length), 1, answers);
        fwrite(answer.constData(), 1, answer.size(), answers);
        fflush(answers);
    }
    return 0;
}

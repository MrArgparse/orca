/*
 * SPDX-FileCopyrightText: 2012 Peter Penz <peter.penz19@gmail.com>
 * SPDX-FileCopyrightText: 2013 Vishesh Handa <me@vhanda.in>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef KBALOO_ROLESPROVIDER_H
#define KBALOO_ROLESPROVIDER_H

#include "dolphin_export.h"
#include "smallhash.h"

#include <KFileMetaData/Properties>

#include <QHash>
#include <QSet>
#include <QVariant>

namespace Baloo
{
class File;
}

/**
 * @brief Allows accessing metadata of a file by providing KFileItemModel roles.
 *
 * Is a helper class for KFileItemModelRolesUpdater to retrieve roles that
 * are only accessible with Baloo.
 */
class DOLPHIN_EXPORT KBalooRolesProvider
{
public:
    static KBalooRolesProvider &instance();
    virtual ~KBalooRolesProvider();

    /**
     * @return Roles that can be provided by KBalooRolesProvider.
     */
    QSet<QByteArray> roles() const;

    /**
     * @return Values for the roles \a roles that can be determined from the file
     *         with the URL \a url.
     */
    SmallHash roleValues(const Baloo::File &file, const QSet<QByteArray> &roles) const;

    /** The same, with the properties of the file @p path already at hand. */
    SmallHash roleValues(const KFileMetaData::PropertyMultiMap &properties, const QString &path, const QSet<QByteArray> &roles) const;

    /** The roles which are read out of the file's contents. */
    QSet<QByteArray> mediaRoles() const;

protected:
    KBalooRolesProvider();

private:
    QSet<QByteArray> m_roles;

    friend struct KBalooRolesProviderSingleton;
};

#endif

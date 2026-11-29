/*
    This file is part of the MTP KIOD module, part of the KDE project.

    SPDX-FileCopyrightText: 2018 Andreas Krutzler <andreas.krutzler@gmx.net>
    SPDX-FileCopyrightText: 2022 Harald Sitter <sitter@kde.org>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "kmtpd.h"

#include <QDBusConnection>
#include <QDebug>

#include <KDirNotify>
#include <KPluginFactory>
#include <Solid/DeviceNotifier>
#include <Solid/GenericInterface>
#include <Solid/PortableMediaPlayer>

#include "daemonadaptor.h"
#include "kiod_kmtpd_debug.h"
#include "mtpprotocols_p.h"
#include "mtpdevice.h"

K_PLUGIN_CLASS_WITH_JSON(KMTPd, "kmtpd.json")

namespace
{
bool isSupportedMtpPlayer(const Solid::Device &device)
{
    if (!device.isDeviceInterface(Solid::DeviceInterface::PortableMediaPlayer)) {
        return false;
    }

    const auto *player = device.as<Solid::PortableMediaPlayer>();
    return player && KMTP::supportsMtpProtocol(player->supportedProtocols());
}

QStringList attachedUdis()
{
    QStringList udis;
    const auto devices = Solid::Device::listFromQuery(KMTP::mtpPlayerPredicate());
    for (const Solid::Device &device : devices) {
        udis.append(device.udi());
    }
    return udis;
}
}

KMTPd::KMTPd(QObject *parent, const QList<QVariant> &parameters)
    : KDEDModule(parent)
{
    Q_UNUSED(parameters)

    LIBMTP_Init();

    auto notifier = Solid::DeviceNotifier::instance();
    connect(notifier, &Solid::DeviceNotifier::deviceAdded, this, &KMTPd::deviceAdded);
    connect(notifier, &Solid::DeviceNotifier::deviceRemoved, this, &KMTPd::deviceRemoved);

    new DaemonAdaptor(this);
}

KMTPd::~KMTPd()
{
    // Release devices
    for (const MTPDevice *device : qAsConst(m_devices)) {
        deviceRemoved(device->udi());
    }
}

QString KMTPd::version() const
{
    return QStringLiteral(LIBMTP_VERSION_STRING);
}

void KMTPd::openAttachedDevices()
{
    QStringList openUdis;
    for (const MTPDevice *device : std::as_const(m_devices)) {
        openUdis.append(device->udi());
    }

    m_openPolicy.openDevices(attachedUdis(), openUdis, [this](const QString &udi) {
        return checkDevice(Solid::Device(udi));
    });
}

bool KMTPd::checkDevice(const Solid::Device &solidDevice)
{
    if (!deviceFromUdi(solidDevice.udi())) {
        qCDebug(LOG_KIOD_KMTPD) << "new device, getting raw devices";

        const Solid::GenericInterface *iface = solidDevice.as<Solid::GenericInterface>();
        if (!iface) {
            qCDebug(LOG_KIOD_KMTPD) << "Solid device " << solidDevice.udi() << " has NOT a Solid::GenericInterface";
            return false;
        }

        const QMap<QString, QVariant> &properties = iface->allProperties();
        const quint32 solidBusNum = properties.value(QStringLiteral("BUSNUM")).toUInt();
        const quint32 solidDevNum = properties.value(QStringLiteral("DEVNUM")).toUInt();

        LIBMTP_raw_device_t *rawdevices = nullptr;
        int numrawdevices;
        LIBMTP_error_number_t err;

        err = LIBMTP_Detect_Raw_Devices(&rawdevices, &numrawdevices);
        switch (err) {
        case LIBMTP_ERROR_CONNECTING:
            qCWarning(LOG_KIOD_KMTPD) << "There has been an error connecting to the devices";
            break;
        case LIBMTP_ERROR_MEMORY_ALLOCATION:
            qCWarning(LOG_KIOD_KMTPD) << "Encountered a Memory Allocation Error";
            break;
        case LIBMTP_ERROR_NONE: {
            qCDebug(LOG_KIOD_KMTPD) << "No Error, continuing";

            for (int i = 0; i < numrawdevices; i++) {
                LIBMTP_raw_device_t *rawDevice = &rawdevices[i];
                uint32_t rawBusNum = rawDevice->bus_location;
                uint32_t rawDevNum = rawDevice->devnum;

                if (rawBusNum == solidBusNum && rawDevNum == solidDevNum) {
                    qCDebug(LOG_KIOD_KMTPD) << "Found device matching the Solid description";

                    LIBMTP_mtpdevice_t *mtpDevice = LIBMTP_Open_Raw_Device_Uncached(rawDevice);
                    if (mtpDevice) {
                        auto device = new MTPDevice(QStringLiteral("/modules/kmtpd/device%1").arg(m_nextDeviceId++), mtpDevice, rawDevice, solidDevice.udi());

                        // Always let MTPDevice know any changes to devices. It might be helpful Daemon interfaces
                        connect(this, &KMTPd::devicesChanged, device, [device] {
                            device->setDevicesUpdatedStatus(true);
                            org::kde::KDirNotify::emitFilesAdded(device->url());
                        });

                        m_devices.append(device);
                        return true;
                    } else {
                        qCWarning(LOG_KIOD_KMTPD) << "LIBMTP_Open_Raw_Device_Uncached: Could not open MTP device";
                    }
                }
            }
        } break;
        case LIBMTP_ERROR_GENERAL:
        default:
            qCWarning(LOG_KIOD_KMTPD) << "Unknown connection error";
            break;
        }
        free(rawdevices);
    }

    return false;
}

MTPDevice *KMTPd::deviceFromUdi(const QString &udi) const
{
    auto deviceIt = std::find_if(m_devices.constBegin(), m_devices.constEnd(), [udi](const MTPDevice *device) {
        return device->udi() == udi;
    });

    return deviceIt == m_devices.constEnd() ? nullptr : *deviceIt;
}

QList<QDBusObjectPath> KMTPd::listDevices()
{
    openAttachedDevices();

    QList<QDBusObjectPath> list;
    for (const auto &device : m_devices) {
        list.append(QDBusObjectPath(device->dbusObjectName()));
    }

    return list;
}

void KMTPd::deviceAdded(const QString &udi)
{
    qCDebug(LOG_KIOD_KMTPD) << "New device attached with udi=" << udi << ". Checking if it supports MTP...";

    const Solid::Device device(udi);
    if (isSupportedMtpPlayer(device)) {
        qCDebug(LOG_KIOD_KMTPD) << "SOLID: New Device with udi=" << udi;

        // A view that still shows the device has to list it again, e.g. after access was allowed on the device
        const QUrl returnedUrl = m_openPolicy.takeReturnedUrl(udi);
        if (!returnedUrl.isEmpty()) {
            org::kde::KDirNotify::emitFilesAdded(returnedUrl);
        }

        Q_EMIT devicesChanged();
        org::kde::KDirNotify::emitFilesAdded(QUrl(QStringLiteral("mtp:/")));
    }
}

void KMTPd::deviceRemoved(const QString &udi)
{
    MTPDevice *device = deviceFromUdi(udi);
    m_openPolicy.deviceRemoved(udi, device ? device->url() : QUrl());
    if (device) {
        qCDebug(LOG_KIOD_KMTPD) << "SOLID: Device with udi=" << udi << " removed.";

        const QUrl url = device->url();

        // When allowing access on the Device side the device is briefly removed and then added again.
        // If we were to signal removal right away that would lead the KDirModel to leave the directory as it thinks
        // the dir no longer exists. To mitigate we delay the removal and if it was a real removal, rather than a
        // temporary remove-add dance, we'll emit it.
        QTimer::singleShot(KMTP::OpenPolicy::returnTime, this, [this, udi, url] {
            if (KMTP::OpenPolicy::isGone(udi, attachedUdis())) {
                qCDebug(LOG_KIOD_KMTPD) << "executing scheduled removal of " << udi;
                org::kde::KDirNotify::emitFilesRemoved({url});
            }
        });

        Q_EMIT devicesChanged();
        m_devices.removeOne(device);
        delete device;
    }
}

#include "kmtpd.moc"
#include "moc_kmtpd.cpp"

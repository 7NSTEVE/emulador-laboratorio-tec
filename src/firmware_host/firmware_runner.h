#pragma once
// IFirmwareRunner — Interfaz comun para hosts de firmware real en bucle local (127.0.0.1)
// compartida por GDS-1202B, NanoVNA-H4, tinySA Ultra y perfiles futuros (Bus v2 + legacy).

#include "firmware_host/instrument_profile.h"

#include <QJsonObject>
#include <QObject>
#include <QSize>
#include <QString>

namespace lab::firmware {

class IFirmwareRunner : public QObject {
    Q_OBJECT
public:
    explicit IFirmwareRunner(QObject *parent = nullptr) : QObject(parent) {}
    ~IFirmwareRunner() override = default;

    virtual QString profileId() const = 0;
    virtual QSize lcdSize() const = 0;
    virtual bool start(QString *errOut = nullptr) = 0;
    virtual void shutdown() = 0;
    virtual bool isVmReady() const = 0;
    virtual QJsonObject statusJson() = 0;
};

} // namespace lab::firmware

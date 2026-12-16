#pragma once
#include <QVector3D>
#include <string>

// Arduino UNO R3, A000066 connector pinout and outline, mm. Coordinates
// describe only the 3D terminals; circuit identity remains ARD:<name>.
// https://docs.arduino.cc/resources/datasheets/A000066-datasheet.pdf
inline QVector3D unoHeaderPosition(const std::string& name, QVector3D& tangent) {
    tangent = QVector3D(0, 1, 0);
    constexpr float pitch = 2.54f;
    // Top edge: D7/D8 have a .160" gap, not the .100" pin pitch.
    float x = 40.64f, z = 50.8f; // first GND on the power header
    for (int i = 0; i < 14; ++i) {
        if (name == "D" + std::to_string(i)) {
            x = 63.5f - i * pitch - (i >= 8 ? 1.524f : 0.f);
            z = 2.54f;
            break;
        }
    }
    if (name.size() == 2 && name[0] == 'A' && name[1] >= '0' && name[1] <= '5')
        x = 50.8f + (name[1] - '0') * pitch;
    else if (name == "5V") x = 38.1f;
    else if (name == "3V3") x = 35.56f;
    return QVector3D((x - 11.f) * .001f, .0125f, (z + 246.f) * .001f);
}

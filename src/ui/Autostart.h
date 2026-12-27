// Starting with the desktop: an entry in the folder every desktop looks through at login.
#pragma once
#include <QString>

namespace autostart {
QString path();
bool on();
bool set(bool on); // false if it could not be written
}

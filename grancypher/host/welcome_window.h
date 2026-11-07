#ifndef GRANCYPHER_HOST_WELCOME_WINDOW_H_
#define GRANCYPHER_HOST_WELCOME_WINDOW_H_
#include "grancypher/core/app_settings.h"
#include "grancypher/core/profile_manager.h"
#include <QString>
class QWidget;
namespace grancypher {
enum class WelcomeResult { kCancelled, kReady, kRestartRequired };
bool ValidateWelcomeDirectories(const QString& profile, const QString& cache, QString* error);
WelcomeResult ShowWelcomeWindow(QWidget* parent, AppSettings& settings,
    ProfileManager& profiles, const std::string& identity, bool first_run);
}
#endif

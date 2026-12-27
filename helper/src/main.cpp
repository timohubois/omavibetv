#include "preview.hpp"
#include "stock.hpp"
#include "vault.hpp"
#ifndef OMAVIBETV_SIMULATED
#include "usb_access.hpp"
#endif

#include <cstdio>
#include <cstring>
#include <csignal>
#include <sys/prctl.h>
#include <sys/stat.h>

namespace tv {
void emit(Json event) {
    auto line = event.dump();
    std::puts(line.c_str());
    std::fflush(stdout);
}

static Json run(std::span<char*> args) {
    require(!args.empty(), "usage");
    const std::string_view op(args[0]);
    if (op == "detect" && args.size() == 1) {
        Json result = {{"candidates", detect()},
                       {"usbRestore", false},
                       {"usbInstall", false},
                       {"pending", Json::array()},
                       {"recoverable", Json::array()}};
#ifdef OMAVIBETV_USB_RESTORE
        result["usbRestore"] = true;
        listRecovery(result);
        result["recoveryKeys"] = stock::recoveryKeys();
        result["recoveryReady"] = !result["recoveryKeys"].empty();
#endif
#ifdef OMAVIBETV_USB_INSTALL
        result["usbInstall"] = true;
#endif
#ifndef OMAVIBETV_SIMULATED
        result["usbAccess"] = missingUsbAccess(result.at("candidates"));
#endif
        return result;
    }
#ifndef OMAVIBETV_SIMULATED
    if (op == "authorize") {
        require(args.size() == 4 && std::string_view(args[3]) == "--confirm-access",
                "confirmation_required");
        return authorizeUsb(args[1], args[2]);
    }
#ifdef OMAVIBETV_USB_INSTALL
    if (op == "preview" && args.size() == 1)
        return preview();
#endif
    if (op == "vault-status" || op == "remember" || op == "recall" || op == "forget-token")
        return vault(args);
#endif
#ifdef OMAVIBETV_USB_INSTALL
    if (op == "ota-code" || op == "ota") return network(args);
#endif
    if (op == "wifi" || op == "lan" || op == "pair" || op == "discover" || op == "challenge" ||
        op == "forget-wifi" || op == "invite" || op == "wifi-on")
        return network(args);
    if (op == "info" && (args.size() == 2 || args.size() == 8))
        return info(args[1], args.size() == 2 ? Json(nullptr) : syncProfile(args.subspan(2)));
    if (op == "sync" && args.size() == 10) {
        validateId(args[2]);
        auto profile = syncProfile(args.subspan(4));
        profile["brightness"] = brightness(args[3]);
        return info(args[1], profile, args[2]);
    }
#ifdef OMAVIBETV_USB_RESTORE
    if (op == "prepare") {
        require(args.size() == 4 && std::string_view(args[3]) == "--confirm-prepare",
                "confirmation_required");
        return stock::prepare(args[1], args[2]);
    }
#endif
    if (op == "simulate-install" && args.size() == 3) {
        const auto recovery = stock::load(args[1]);
        const auto custom = stock::loadInstall(recovery, args[2]);
        stock::MemoryTarget target(&recovery);
        stock::restore(custom, target.id, target);
        stock::restore(recovery, target.id, target);
        return {{"operation", op},
                {"simulated", true},
                {"recoveryKey", recovery.backup.key()},
                {"firmware", omaVersion},
                {"applicationSha256", omaSha256},
                {"verifiedBytes", flashSize},
                {"recovered", recovery.backup.version}};
    }
    if (op == "simulate-restore" && args.size() == 2) {
        const auto recovery = stock::load(args[1]);
        stock::MemoryTarget target(&recovery);
        stock::restore(recovery, stock::MemoryTarget::id, target);
        return {{"operation", op},
                {"simulated", true},
                {"recoveryKey", recovery.backup.key()},
                {"firmware", recovery.backup.version},
                {"verifiedBytes", flashSize},
                {"preservedCalibrationBytes", stock::sector}};
    }
    if (op == "install" || op == "upgrade" || op == "reinstall") {
        require(args.size() == 12 && std::string_view(args[5]) == "--confirm-" + std::string(op),
                "confirmation_required");
        validateId(args[4]);
#ifdef OMAVIBETV_USB_INSTALL
        return installUsb(args[1], args[2], args[3], args[4], syncProfile(args.subspan(6)), op);
#else
        throw Error("usb_install_disabled");
#endif
    }
    if (op == "restore" || op == "resume-restore") {
        require(args.size() == 5 && std::string_view(args[4]) == "--confirm-erase",
                "confirmation_required");
        validateId(args[3]);
#ifdef OMAVIBETV_USB_RESTORE
        return restoreUsb(args[1], args[2], args[3], op == "resume-restore");
#else
        throw Error("usb_restore_disabled");
#endif
    }
    throw Error("usage");
}
} // namespace tv

int main(int argc, char** argv) try {
    umask(0077);
    std::signal(SIGPIPE, SIG_IGN);
    tv::require(prctl(PR_SET_DUMPABLE, 0) == 0, "init_failed");
    auto result = tv::run({argv + 1, static_cast<size_t>(argc - 1)});
    result["event"] = "complete";
    tv::emit(result);
    return 0;
} catch (const tv::Error& e) {
    tv::emit({{"event", "error"}, {"code", e.what()}});
    return std::strcmp(e.what(), "usage") == 0 ? 2 : 1;
} catch (...) {
    tv::emit({{"event", "error"}, {"code", "unexpected_failure"}});
    return 1;
}

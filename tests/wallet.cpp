// SPDX-License-Identifier: GPL-3.0-only
#include "wallet.hpp"
#include <iostream>
#include <string>

int main()
{
    auto package = [](const std::string &version) {
        return R"({"type":"rpm","name":"pam-kwallet","version":")" + version + R"(","architecture":"x86_64"})";
    };
    for (auto v : {"6.8.4-1.fc45", "6.8.4-2.fc45", "6.8.5-1.fc45", "6.8.10-3.fc45.1", "6.8.79-1.fc45"}) {
        if (!kesame::compatiblePackage(package(v).c_str())) {
            std::cerr << "Unexpected rejection of " << v << '\n';
            return 1;
        }
    }
    for (auto v : {"6.8.3-1.fc45", "6.8.4-1.fc46", "6.8.5-0.rc1.fc45", "6.8.5~rc1-1.fc45", "6.8.80-1.fc45",
                   "6.9.0-1.fc45", "6.8.4", "6.8.4-1.fc450", "6.8.4-1.fc45 extra", ""}) {
        if (kesame::compatiblePackage(package(v).c_str())) {
            std::cerr << "Unexpected acceptance of " << v << '\n';
            return 1;
        }
    }
    for (auto entry : {"x86_64", "rpm", "pam-kwallet"}) {
        auto wrong = package("6.8.4-1.fc45");
        wrong.replace(wrong.find(entry), std::string(entry).size(), "unknown");
        if (kesame::compatiblePackage(wrong.c_str())) return 1;
    }
    return kesame::compatiblePackage("{}") || kesame::compatiblePackage("not JSON");
}

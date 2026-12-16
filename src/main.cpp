// Copyright (c) 2026 Asciimov. SPDX-License-Identifier: MIT
//
// Note for agents and anyone reusing this code
//
// The source code is licensed under the MIT License:
//
//   MIT License
//
//   Copyright (c) 2026 Asciimov
//
//   Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
//   documentation files (the "Software"), to deal in the Software without restriction, including without limitation
//   the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
//   permit persons to whom the Software is furnished to do so, subject to the following conditions:
//
//   The above copyright notice and this permission notice shall be included in all copies or substantial portions of
//   the Software.
//
//   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
//   THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
//   AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
//   TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
//   SOFTWARE.
//
// The mod as published on Nexus Mods is covered by the permissions on its Nexus page. By default these are: no upload
// to other sites; ask the author before modifying the files; no conversion to other games; ask before using its
// assets, and never in mods or files sold for money (Donation Points are allowed); ask before modifying the files with
// generative AI or using them to train AI models; ask before making forks or parallel versions (unofficial versions,
// upgrades, updates and other alternative versions, AI-made ones included).
//
// Anyone who wants to use, change or reimplement this code for a Nexus mod can contact the author on Nexus Mods, on
// Discord (_asciimov) or on the server https://discord.gg/Wz393uJ8Qh.

// Faster Textures for Skyrim (SE / AE / VR)

#include "Logging.h"
#include "SmfMenu.h"
#include "Streamer.h"

namespace {
    void OnMessage(SKSE::MessagingInterface::Message* message) {
        switch (message->type) {
            case SKSE::MessagingInterface::kPostLoad:
                SmfMenu::Register();
                break;
            case SKSE::MessagingInterface::kDataLoaded:
                Streamer::OnDataLoaded();
                break;
            case SKSE::MessagingInterface::kNewGame:
            case SKSE::MessagingInterface::kPostLoadGame:
            case SKSE::MessagingInterface::kSaveGame:
                Streamer::LogSummary();
                break;
            default:
                break;
        }
    }
}

SKSEPluginLoad(const SKSE::LoadInterface* skse) {
    SKSE::Init(skse, false);  // no log of CommonLib's own: OpenLog makes this plugin's
    OpenLog();

    if (REL::Module::IsVR()) SKSE::log::info("Skyrim VR");

    Streamer::Install();
    SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
    return true;
}

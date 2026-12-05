#include "pch.h"
#include "Suggestions.h"
#include "DeleteGuard.h"
#include "Listing.h"

#include <ShlObj.h>
#include <sddl.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

namespace FileSize::Core
{
    namespace
    {
        std::wstring Trimmed(std::wstring path)
        {
            while (path.size() > 3 && path.back() == L'\\') path.pop_back();
            return path;
        }

        std::wstring Known(KNOWNFOLDERID const& id)
        {
            PWSTR path = nullptr;
            std::wstring result;
            if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &path)) && path) result = path;
            CoTaskMemFree(path);
            return Trimmed(result);
        }

        /// path is folder or inside it.
        bool IsWithin(std::wstring_view path, std::wstring_view folder)
        {
            if (folder.empty() || path.size() < folder.size()) return false;
            if (!SameName(path.substr(0, folder.size()), folder)) return false;
            return path.size() == folder.size() || folder.back() == L'\\' || path[folder.size()] == L'\\';
        }

        bool IsOneOf(std::wstring_view name, std::initializer_list<wchar_t const*> names)
        {
            for (auto n : names)
                if (SameName(name, n)) return true;
            return false;
        }

        std::wstring_view FileName(std::wstring_view path)
        {
            auto slash = path.find_last_of(L'\\');
            return slash == std::wstring_view::npos ? path : path.substr(slash + 1);
        }

        bool IsDiskImage(std::wstring_view path)
        {
            auto ext = ExtensionOf(FileName(path));
            return IsOneOf(ext, { L".iso", L".img", L".vhd", L".vhdx", L".vmdk", L".vdi", L".qcow2" });
        }

        bool IsInstaller(std::wstring_view name)
        {
            auto ext = ExtensionOf(name);
            return IsOneOf(ext, { L".exe", L".msi", L".msix", L".msixbundle", L".appx", L".appxbundle" });
        }

        /// Where the lists never reach: Windows, the programs, and every
        /// app's own data (whose caches are named one by one instead).
        ProtectedFolders OffLimits(SuggestionPlaces const& places)
        {
            ProtectedFolders folders;
            folders.Sealed = places.System;
            for (auto const& p : { places.LocalAppData, places.RoamingAppData })
                if (!p.empty()) folders.Careful.push_back(p);
            if (!places.Profile.empty()) folders.Careful.push_back(places.Profile + L"\\AppData");
            return folders;
        }

        SelectedItem FolderItem(DirTree const& tree, NodeId id)
        {
            auto const& node = tree[id];
            SelectedItem item;
            item.Path = tree.PathOf(id);
            item.IsFolder = true;
            item.Size = node.Total.Size;
            item.OnDisk = node.Total.OnDisk;
            item.Modified = node.Modified;
            return item;
        }

        /// The folder at a path made of a known folder and names under it,
        /// where "*" is every folder at that level: Chrome's profiles.
        void Resolve(DirTree const& tree, std::wstring const& base, std::wstring_view relative,
                     std::vector<NodeId>& found)
        {
            if (base.empty() || !IsWithin(base, tree.RootPath())) return;
            NodeId start = tree.Find(base);
            if (start == NoNode) return;

            std::vector<NodeId> level{ start };
            while (!relative.empty() && !level.empty())
            {
                auto slash = relative.find(L'\\');
                auto part = relative.substr(0, slash);
                relative = slash == std::wstring_view::npos ? std::wstring_view{} : relative.substr(slash + 1);

                std::vector<NodeId> next;
                for (NodeId at : level)
                {
                    if (part == L"*")
                    {
                        for (NodeId child : tree.Children(at))
                            if (!(tree[child].Flags & Link)) next.push_back(child);
                    }
                    else if (NodeId child = tree.FindChild(at, part); child != NoNode && !(tree[child].Flags & Link))
                        next.push_back(child);
                }
                level = std::move(next);
            }
            found.insert(found.end(), level.begin(), level.end());
        }

        enum class Base { Local, Roaming, Profile };

        struct CacheRule
        {
            Base Under;
            wchar_t const* Path;
            wchar_t const* Owner;
        };

        /// Caches their programs fill again by themselves. Folders, not
        /// what is in them: each program makes its folder again too.
        constexpr CacheRule CacheRules[] = {
            { Base::Local, L"Google\\Chrome\\User Data\\*\\Cache", L"Chrome" },
            { Base::Local, L"Google\\Chrome\\User Data\\*\\Code Cache", L"Chrome" },
            { Base::Local, L"Google\\Chrome\\User Data\\*\\GPUCache", L"Chrome" },
            { Base::Local, L"Google\\Chrome\\User Data\\*\\Service Worker\\CacheStorage", L"Chrome" },
            { Base::Local, L"Microsoft\\Edge\\User Data\\*\\Cache", L"Microsoft Edge" },
            { Base::Local, L"Microsoft\\Edge\\User Data\\*\\Code Cache", L"Microsoft Edge" },
            { Base::Local, L"Microsoft\\Edge\\User Data\\*\\GPUCache", L"Microsoft Edge" },
            { Base::Local, L"Microsoft\\Edge\\User Data\\*\\Service Worker\\CacheStorage", L"Microsoft Edge" },
            { Base::Local, L"BraveSoftware\\Brave-Browser\\User Data\\*\\Cache", L"Brave" },
            { Base::Local, L"BraveSoftware\\Brave-Browser\\User Data\\*\\Code Cache", L"Brave" },
            { Base::Local, L"Mozilla\\Firefox\\Profiles\\*\\cache2", L"Firefox" },
            { Base::Roaming, L"Code\\Cache", L"Visual Studio Code" },
            { Base::Roaming, L"Code\\CachedData", L"Visual Studio Code" },
            { Base::Roaming, L"Code\\Code Cache", L"Visual Studio Code" },
            { Base::Roaming, L"discord\\Cache", L"Discord" },
            { Base::Roaming, L"discord\\Code Cache", L"Discord" },
            { Base::Roaming, L"Slack\\Cache", L"Slack" },
            { Base::Roaming, L"Slack\\Code Cache", L"Slack" },
            { Base::Roaming, L"Spotify\\Data", L"Spotify" },
            { Base::Local, L"Spotify\\Data", L"Spotify" },
            { Base::Local, L"npm-cache", L"npm" },
            { Base::Roaming, L"npm-cache", L"npm" },
            { Base::Local, L"Yarn\\Cache", L"Yarn" },
            { Base::Local, L"pip\\Cache", L"pip" },
            { Base::Local, L"NuGet\\v3-cache", L"NuGet" },
            { Base::Profile, L".nuget\\packages", L"NuGet" },
            { Base::Local, L"go-build", L"Go" },
            { Base::Profile, L".gradle\\caches", L"Gradle" },
            { Base::Profile, L".m2\\repository", L"Maven" },
            { Base::Profile, L".cargo\\registry\\cache", L"Cargo" },
            { Base::Local, L"D3DSCache", L"DirectX" },
            { Base::Local, L"NVIDIA\\DXCache", L"NVIDIA" },
            { Base::Local, L"NVIDIA\\GLCache", L"NVIDIA" },
            { Base::Local, L"AMD\\DxCache", L"AMD" },
            { Base::Local, L"AMD\\GLCache", L"AMD" },
            { Base::Local, L"Microsoft\\Windows\\INetCache", L"Windows" },
        };

        struct BuildRule
        {
            wchar_t const* Name;
            /// In the parent, ';' between choices; empty: checked in the tree.
            wchar_t const* Marker;
            /// A name people give their own folders too: looked inside when
            /// it is not build output itself.
            bool Common;
        };

        /// Folders a build or an install makes, and the file that shows the
        /// folder beside it is a project of that kind. Inside the others
        /// is only more of the same - packages with node_modules of their
        /// own - which goes with them or stays with them.
        constexpr BuildRule BuildRules[] = {
            { L"node_modules", L"package.json", false },
            { L"target", L"Cargo.toml;pom.xml", true },
            { L"bin", L"*.csproj;*.fsproj;*.vbproj", true },
            { L"obj", L"*.csproj;*.fsproj;*.vbproj", false },
            { L".vs", L"*.sln;*.slnx", false },
            { L".gradle", L"build.gradle;build.gradle.kts;settings.gradle;settings.gradle.kts", false },
            { L"build", L"build.gradle;build.gradle.kts;settings.gradle;settings.gradle.kts", true },
            { L".venv", L"", false },
            { L"venv", L"", false },
            { L"Library", L"", true },
        };

        /// A rule with no marker file: the tree shows the project itself.
        bool ConfirmedInTree(DirTree const& tree, NodeId folder, std::wstring_view name)
        {
            NodeId parent = tree[folder].Parent;
            // A Python environment: its own Scripts or bin, and Lib or lib.
            if (SameName(name, L".venv") || SameName(name, L"venv"))
                return (tree.FindChild(folder, L"Scripts") != NoNode || tree.FindChild(folder, L"bin") != NoNode) &&
                       tree.FindChild(folder, L"Lib") != NoNode;
            // A Unity project: Assets and ProjectSettings beside it.
            if (SameName(name, L"Library"))
                return parent != NoNode && tree.FindChild(parent, L"Assets") != NoNode &&
                       tree.FindChild(parent, L"ProjectSettings") != NoNode;
            return false;
        }

        /// Any of the patterns, ';' between them, matches a file in folder.
        bool HasMarker(std::wstring const& folder, std::wstring_view patterns)
        {
            while (!patterns.empty())
            {
                auto semi = patterns.find(L';');
                auto pattern = patterns.substr(0, semi);
                patterns = semi == std::wstring_view::npos ? std::wstring_view{} : patterns.substr(semi + 1);

                WIN32_FIND_DATAW data{};
                HANDLE find = FindFirstFileExW(JoinPath(folder, pattern).c_str(), FindExInfoBasic, &data,
                                               FindExSearchNameMatch, nullptr, 0);
                if (find == INVALID_HANDLE_VALUE) continue;
                bool file = false;
                do file = file || !(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
                while (!file && FindNextFileW(find, &data));
                FindClose(find);
                if (file) return true;
            }
            return false;
        }

        /// Never looked inside for projects: Windows, the programs, app data,
        /// every profile's AppData, and the drive's own system folders.
        std::set<NodeId> ClosedFolders(DirTree const& tree, SuggestionPlaces const& places)
        {
            auto offLimits = OffLimits(places);
            std::set<NodeId> closed;
            for (auto const* list : { &offLimits.Sealed, &offLimits.Careful })
                for (auto const& path : *list)
                    if (IsWithin(path, tree.RootPath()))
                        if (NodeId id = tree.Find(path); id != NoNode) closed.insert(id);
            if (tree.RootPath().size() == 3)
                if (NodeId users = tree.FindChild(tree.Root(), L"Users"); users != NoNode)
                    for (NodeId profile : tree.Children(users))
                        if (NodeId appData = tree.FindChild(profile, L"AppData"); appData != NoNode)
                            closed.insert(appData);
            if (tree.RootPath().size() == 3)
                for (NodeId child : tree.Children(tree.Root()))
                {
                    auto name = tree.Name(child);
                    if (name.starts_with(L"$") || SameName(name, L"System Volume Information") ||
                        SameName(name, L"Windows") || SameName(name, L"Recovery"))
                        closed.insert(child);
                }
            return closed;
        }

        /// The latest change in a folder, its own or anything's below it.
        std::int64_t LatestIn(DirTree const& tree, NodeId id)
        {
            std::int64_t latest = 0;
            std::vector<NodeId> stack{ id };
            while (!stack.empty())
            {
                NodeId at = stack.back();
                stack.pop_back();
                latest = std::max(latest, tree[at].Modified);
                for (NodeId child : tree.Children(at))
                    if (!(tree[child].Flags & Link)) stack.push_back(child);
            }
            return latest;
        }

        void DraftCleanup(SuggestionDraft& draft, DirTree const& tree, SuggestionPlaces const& places, std::int64_t now)
        {
            std::set<NodeId> taken;
            auto add = [&](NodeId id, SuggestionReason reason, std::wstring detail = {}, std::int64_t since = 0)
            {
                if (!taken.insert(id).second) return;
                Suggestion s;
                s.Item = FolderItem(tree, id);
                s.Reason = reason;
                s.Detail = std::move(detail);
                s.Since = since;
                draft.Found.push_back(std::move(s));
            };

            // Temp: what is in it, not the folder itself, and nothing from
            // the last day - an installer may be using it.
            if (!places.Temp.empty() && IsWithin(places.Temp, tree.RootPath()))
            {
                if (NodeId temp = tree.Find(places.Temp); temp != NoNode)
                {
                    for (NodeId child : tree.Children(temp))
                    {
                        auto const& node = tree[child];
                        if (!(node.Flags & Link) && node.Total.OnDisk > 0 && node.Modified < now - Day)
                            add(child, SuggestionReason::Temp);
                    }
                    draft.ListTemp = true;
                }
            }

            for (auto const& rule : CacheRules)
            {
                auto const& base = rule.Under == Base::Local ? places.LocalAppData
                                   : rule.Under == Base::Roaming ? places.RoamingAppData : places.Profile;
                std::vector<NodeId> found;
                Resolve(tree, base, rule.Path, found);
                for (NodeId id : found)
                    if (tree[id].Total.OnDisk >= MinCleanup) add(id, SuggestionReason::Cache, rule.Owner);
            }

            std::vector<NodeId> dumps;
            Resolve(tree, places.LocalAppData, L"CrashDumps", dumps);
            for (NodeId id : dumps)
                if (tree[id].Total.OnDisk >= MinCleanup) add(id, SuggestionReason::CrashDumps);

            // Build output, anywhere but Windows, the programs and app data.
            // Each folder's latest change, its own or any below it: a project
            // counts as left alone when nothing in it has changed for months.
            std::vector<NodeId> order;
            std::vector<NodeId> stack{ tree.Root() };
            while (!stack.empty())
            {
                NodeId at = stack.back();
                stack.pop_back();
                order.push_back(at);
                for (NodeId child : tree.Children(at))
                    if (!(tree[child].Flags & Link)) stack.push_back(child);
            }
            std::vector<std::int64_t> latest(tree.NodeCount(), 0);
            for (auto it = order.rbegin(); it != order.rend(); ++it)
            {
                NodeId at = *it;
                latest[at] = std::max(latest[at], tree[at].Modified);
                if (NodeId parent = tree[at].Parent; parent != NoNode && at != tree.Root())
                    latest[parent] = std::max(latest[parent], latest[at]);
            }

            auto closed = ClosedFolders(tree, places);
            stack.assign(1, tree.Root());
            while (!stack.empty())
            {
                NodeId at = stack.back();
                stack.pop_back();
                for (NodeId child : tree.Children(at))
                {
                    auto const& node = tree[child];
                    if ((node.Flags & Link) || closed.count(child)) continue;
                    auto name = tree.Name(child);

                    BuildRule const* rule = nullptr;
                    for (auto const& r : BuildRules)
                        if (SameName(name, r.Name)) rule = &r;
                    if (!rule)
                    {
                        stack.push_back(child);
                        continue;
                    }

                    // A common name is looked inside unless the tree already
                    // shows it is build output: a Unity project's Library
                    // holds Gradle builds of its own.
                    bool generated = *rule->Marker == 0 && ConfirmedInTree(tree, child, name);
                    bool descend = rule->Common && !generated;

                    NodeId project = node.Parent;
                    bool candidate = node.Total.OnDisk >= MinCleanup && latest[project] < now - StaleProject &&
                                     !taken.count(child);
                    if (!candidate)
                    {
                        if (descend) stack.push_back(child);
                        continue;
                    }

                    Suggestion s;
                    s.Item = FolderItem(tree, child);
                    s.Reason = SuggestionReason::BuildOutput;
                    s.Detail = tree.PathOf(project);
                    s.Since = latest[project];

                    if (*rule->Marker == 0)
                    {
                        if (generated)
                        {
                            taken.insert(child);
                            draft.Found.push_back(std::move(s));
                        }
                        else if (descend) stack.push_back(child);
                    }
                    else
                    {
                        draft.Unconfirmed.push_back({ std::move(s), rule->Marker });
                    }
                }
            }

            draft.ListDownloads = !places.Downloads.empty() && IsWithin(places.Downloads, tree.RootPath());
        }

        /// Somewhere a program fills by itself: build output, packages, a
        /// repository's history, or any profile's app data. Its large files
        /// are copies of one another by nature - a build's .so and its
        /// stripped twin - and none of them is the user's own.
        bool InMadeFolder(std::wstring_view path)
        {
            while (!path.empty())
            {
                auto slash = path.find(L'\\');
                auto part = path.substr(0, slash);
                if (IsOneOf(part, { L"AppData", L"node_modules", L"obj", L"bin", L"target", L"build", L".vs",
                                    L".gradle", L".venv", L"venv", L"Library", L"PackageCache", L".git", L".nuget",
                                    L"$Recycle.Bin" }))
                    return true;
                if (slash == std::wstring_view::npos) break;
                path = path.substr(slash + 1);
            }
            return false;
        }

        /// The drive's largest files that are the user's own: not Windows',
        /// a program's, or an app's data.
        void DraftLarge(SuggestionDraft& draft, DirTree const& tree, SuggestionPlaces const& places,
                        std::uint64_t smallest)
        {
            auto offLimits = OffLimits(places);
            for (auto const& top : tree.TopFiles())
            {
                if (top.Size < smallest || top.Folder == NoNode || !tree.IsLive(top.Folder)) continue;
                SelectedItem item;
                item.Path = JoinPath(tree.PathOf(top.Folder), top.Name);
                if (AssessDelete(item.Path, offLimits) != DeleteRisk::Fine) continue;
                // Below the drive (or the folder scanned): the names above it
                // are not the user's choice.
                if (InMadeFolder(std::wstring_view(item.Path).substr(std::min(item.Path.size(), tree.RootPath().size()))))
                    continue;
                item.Size = top.Size;
                item.OnDisk = top.OnDisk;
                item.Modified = top.Modified;
                draft.Large.push_back(std::move(item));
            }
        }

        /// Downloads' folders left alone for months; its files are listed
        /// from the disk.
        void DraftDownloads(SuggestionDraft& draft, DirTree const& tree, SuggestionPlaces const& places, std::int64_t now)
        {
            if (places.Downloads.empty() || !IsWithin(places.Downloads, tree.RootPath())) return;
            NodeId downloads = tree.Find(places.Downloads);
            if (downloads == NoNode) return;
            for (NodeId child : tree.Children(downloads))
            {
                if ((tree[child].Flags & Link) || tree[child].Total.OnDisk < MinCleanup) continue;
                auto latest = LatestIn(tree, child);
                if (latest >= now - OldDownloadAge) continue;
                draft.Found.push_back({ FolderItem(tree, child), SuggestionReason::OldDownload, {}, latest });
            }
            draft.ListOldDownloads = true;
        }

        /// Windows' leftovers: what an upgrade keeps, and what updates and
        /// crashes leave, inside folders Windows fills again by itself.
        void DraftWindows(SuggestionDraft& draft, DirTree const& tree, SuggestionPlaces const& places, std::int64_t now)
        {
            auto add = [&](NodeId id, SuggestionReason reason)
            {
                if (id == NoNode || (tree[id].Flags & Link) || tree[id].Total.OnDisk < MinCleanup) return;
                draft.Found.push_back({ FolderItem(tree, id), reason });
            };

            // At the root of Windows' drive.
            if (!places.SystemDrive.empty() && IsWithin(places.SystemDrive, tree.RootPath()))
                if (NodeId root = tree.Find(places.SystemDrive); root != NoNode)
                {
                    add(tree.FindChild(root, L"Windows.old"), SuggestionReason::WindowsOld);
                    for (auto name : { L"$Windows.~BT", L"$Windows.~WS", L"$GetCurrent", L"$SysReset" })
                        add(tree.FindChild(root, name), SuggestionReason::UpgradeFiles);
                }

            // Inside Windows: what is in these folders, not the folders.
            struct Leftover
            {
                wchar_t const* Path;
                SuggestionReason Reason;
            };
            static constexpr Leftover leftovers[] = {
                { L"SoftwareDistribution\\Download", SuggestionReason::UpdateCache },
                { L"ServiceProfiles\\NetworkService\\AppData\\Local\\Microsoft\\Windows\\DeliveryOptimization\\Cache",
                  SuggestionReason::DeliveryCache },
                { L"Temp", SuggestionReason::Temp },
                { L"Minidump", SuggestionReason::SystemDump },
                { L"LiveKernelReports", SuggestionReason::SystemDump },
            };
            if (places.Windows.empty() || !IsWithin(places.Windows, tree.RootPath())) return;
            for (auto const& leftover : leftovers)
            {
                std::vector<NodeId> found;
                Resolve(tree, places.Windows, leftover.Path, found);
                for (NodeId folder : found)
                {
                    for (NodeId child : tree.Children(folder))
                        if (leftover.Reason != SuggestionReason::Temp || tree[child].Modified < now - Day)
                            add(child, leftover.Reason);
                    draft.ListWindows.push_back({ tree.PathOf(folder), leftover.Reason });
                }
            }
        }

        /// A folder name as a product and its version: "Rider2024.2" is
        /// "rider" and 2024, 2; "34.0.0" is "" and 34, 0, 0.
        struct VersionName
        {
            std::wstring Stem;
            std::vector<std::uint64_t> Parts;
        };
        VersionName ParseVersion(std::wstring_view name)
        {
            VersionName v;
            std::uint64_t number = 0;
            bool inNumber = false;
            for (wchar_t c : name)
            {
                if (c >= L'0' && c <= L'9')
                {
                    if (number < 100'000'000'000ull) number = number * 10 + (c - L'0');
                    inNumber = true;
                    continue;
                }
                if (inNumber) v.Parts.push_back(number);
                number = 0;
                inNumber = false;
                if (c != L'.') v.Stem.push_back(static_cast<wchar_t>(towlower(c)));
            }
            if (inNumber) v.Parts.push_back(number);
            return v;
        }

        /// Folders of SDKs and tools that keep each version beside the last,
        /// and leave the old ones when a new one comes.
        constexpr CacheRule VersionRules[] = {
            { Base::Local, L"Android\\Sdk\\platforms", nullptr },
            { Base::Local, L"Android\\Sdk\\build-tools", nullptr },
            { Base::Local, L"Android\\Sdk\\system-images", nullptr },
            { Base::Local, L"Android\\Sdk\\ndk", nullptr },
            { Base::Local, L"Android\\Sdk\\cmake", nullptr },
            { Base::Profile, L".gradle\\wrapper\\dists", nullptr },
            { Base::Local, L"JetBrains", nullptr },
            { Base::Roaming, L"JetBrains", nullptr },
        };

        void DraftVersions(SuggestionDraft& draft, DirTree const& tree, SuggestionPlaces const& places)
        {
            auto baseOf = [&](Base under) -> std::wstring const&
            {
                return under == Base::Local ? places.LocalAppData : under == Base::Roaming ? places.RoamingAppData : places.Profile;
            };

            // Each product's versions: all but the newest.
            for (auto const& rule : VersionRules)
            {
                std::vector<NodeId> found;
                Resolve(tree, baseOf(rule.Under), rule.Path, found);
                for (NodeId folder : found)
                {
                    std::map<std::wstring, std::vector<std::pair<std::vector<std::uint64_t>, NodeId>>> products;
                    for (NodeId child : tree.Children(folder))
                    {
                        if (tree[child].Flags & Link) continue;
                        auto version = ParseVersion(tree.Name(child));
                        if (!version.Parts.empty()) products[version.Stem].push_back({ version.Parts, child });
                    }
                    for (auto& [stem, versions] : products)
                    {
                        if (versions.size() < 2) continue;
                        std::sort(versions.begin(), versions.end());
                        auto newest = std::wstring(tree.Name(versions.back().second));
                        for (std::size_t i = 0; i + 1 < versions.size(); ++i)
                        {
                            NodeId id = versions[i].second;
                            if (tree[id].Total.OnDisk < MinCleanup) continue;
                            draft.Found.push_back({ FolderItem(tree, id), SuggestionReason::OlderVersion, newest });
                        }
                    }
                }
            }

            // Phone backups: the newest is kept.
            for (auto [under, path] : { std::pair{ Base::Roaming, L"Apple Computer\\MobileSync\\Backup" },
                                        std::pair{ Base::Profile, L"Apple\\MobileSync\\Backup" } })
            {
                std::vector<NodeId> found;
                Resolve(tree, baseOf(under), path, found);
                for (NodeId folder : found)
                {
                    std::vector<std::pair<std::int64_t, NodeId>> backups;
                    for (NodeId child : tree.Children(folder))
                        if (!(tree[child].Flags & Link)) backups.push_back({ LatestIn(tree, child), child });
                    if (backups.size() < 2) continue;
                    std::sort(backups.begin(), backups.end());
                    for (std::size_t i = 0; i + 1 < backups.size(); ++i)
                        if (tree[backups[i].second].Total.OnDisk >= MinCleanup)
                            draft.Found.push_back({ FolderItem(tree, backups[i].second), SuggestionReason::PhoneBackup, {},
                                                    backups[i].first });
                }
            }

            // Unity editors, and the projects that say which they use.
            for (auto const& editors : places.UnityEditors)
            {
                if (editors.empty() || !IsWithin(editors, tree.RootPath())) continue;
                if (NodeId folder = tree.Find(editors); folder != NoNode)
                    for (NodeId child : tree.Children(folder))
                        if (!(tree[child].Flags & Link)) draft.Editors.push_back(FolderItem(tree, child));
            }
            auto closed = ClosedFolders(tree, places);
            std::vector<NodeId> stack{ tree.Root() };
            while (!stack.empty())
            {
                NodeId at = stack.back();
                stack.pop_back();
                if (tree.FindChild(at, L"Assets") != NoNode && tree.FindChild(at, L"ProjectSettings") != NoNode)
                {
                    draft.UnityProjects.push_back(tree.PathOf(at));
                    continue;
                }
                for (NodeId child : tree.Children(at))
                    if (!(tree[child].Flags & Link) && !closed.count(child)) stack.push_back(child);
            }
        }

        /// The editor a Unity project was last opened with, from its
        /// ProjectSettings\ProjectVersion.txt: "m_EditorVersion: 2022.3.10f1".
        std::wstring EditorOf(std::wstring const& project)
        {
            HANDLE file = CreateFileW(JoinPath(project, L"ProjectSettings\\ProjectVersion.txt").c_str(), GENERIC_READ,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (file == INVALID_HANDLE_VALUE) return {};
            char buffer[2048]{};
            DWORD read = 0;
            ReadFile(file, buffer, sizeof(buffer) - 1, &read, nullptr);
            CloseHandle(file);

            std::string_view text(buffer, read);
            constexpr std::string_view key = "m_EditorVersion:";
            auto at = text.find(key);
            if (at == std::string_view::npos) return {};
            auto rest = text.substr(at + key.size());
            while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
            auto end = rest.find_first_of("\r\n ");
            rest = rest.substr(0, end);
            return std::wstring(rest.begin(), rest.end());
        }

        /// The current user's SID as text, the name of their folder in
        /// each drive's Recycle Bin.
        std::wstring CurrentUserSid()
        {
            HANDLE token = nullptr;
            if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
            std::vector<unsigned char> buffer(256);
            DWORD needed = 0;
            std::wstring result;
            if (GetTokenInformation(token, TokenUser, buffer.data(), static_cast<DWORD>(buffer.size()), &needed))
            {
                LPWSTR text = nullptr;
                if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &text))
                {
                    result = text;
                    LocalFree(text);
                }
            }
            CloseHandle(token);
            return result;
        }

        /// Files whose bytes are not all on this PC - OneDrive's online-only
        /// files - would be downloaded by reading them.
        bool IsLocal(std::wstring const& path)
        {
            DWORD attributes = GetFileAttributesW(path.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) return false;
            return !(attributes & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN |
                                   FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_DIRECTORY));
        }

        /// The file's ID on its volume; 0 where it cannot be read.
        std::uint64_t FileIdOf(std::wstring const& path)
        {
            HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            if (file == INVALID_HANDLE_VALUE) return 0;
            BY_HANDLE_FILE_INFORMATION info{};
            std::uint64_t id = 0;
            if (GetFileInformationByHandle(file, &info))
                id = (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
            CloseHandle(file);
            return id;
        }

        /// Downloads and Temp lose their copies first; then the copy with the
        /// shorter path stays, then the older.
        bool KeepBefore(SelectedItem const& a, SelectedItem const& b, SuggestionPlaces const& places)
        {
            auto passing = [&](SelectedItem const& item)
            { return IsWithin(item.Path, places.Downloads) || IsWithin(item.Path, places.Temp); };
            if (passing(a) != passing(b)) return !passing(a);
            if (a.Path.size() != b.Path.size()) return a.Path.size() < b.Path.size();
            return a.Modified < b.Modified;
        }

        /// What was learnt about files this session, so a list opened again
        /// does not read them again: by path, size and time, which a change
        /// to the file would alter.
        struct ReadCache
        {
            std::mutex Lock;
            std::map<std::wstring, std::uint64_t> Prints;
            std::map<std::wstring, bool> Same;
        };
        ReadCache& Cache()
        {
            static ReadCache cache;
            return cache;
        }
        std::wstring CacheKey(SelectedItem const& item)
        {
            return item.Path + L"|" + std::to_wstring(item.Size) + L"|" + std::to_wstring(item.Modified);
        }

        /// A quick likeness: sixteen 64 KB pieces spread over the file, the
        /// first and the last among them, hashed. Files that differ there
        /// differ, as most same-sized files do. 0 when it cannot be read.
        std::uint64_t Fingerprint(SelectedItem const& item)
        {
            auto key = CacheKey(item);
            {
                std::lock_guard guard(Cache().Lock);
                if (auto it = Cache().Prints.find(key); it != Cache().Prints.end()) return it->second;
            }

            HANDLE file = CreateFileW(item.Path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr);
            if (file == INVALID_HANDLE_VALUE) return 0;

            constexpr DWORD Piece = 64u << 10;
            constexpr std::uint64_t Pieces = 16;
            std::vector<unsigned char> buffer(Piece);
            std::uint64_t hash = 1469598103934665603ull;
            bool ok = true;
            auto last = item.Size > Piece ? item.Size - Piece : 0;
            for (std::uint64_t i = 0; i < Pieces && ok; ++i)
            {
                LARGE_INTEGER to{};
                to.QuadPart = static_cast<LONGLONG>(last * i / (Pieces - 1));
                DWORD read = 0;
                if (!SetFilePointerEx(file, to, nullptr, FILE_BEGIN) || !ReadFile(file, buffer.data(), Piece, &read, nullptr))
                    ok = false;
                for (DWORD b = 0; b < read; ++b) hash = (hash ^ buffer[b]) * 1099511628211ull;
            }
            CloseHandle(file);
            if (!ok) return 0;
            if (hash == 0) hash = 1;

            std::lock_guard guard(Cache().Lock);
            Cache().Prints[key] = hash;
            return hash;
        }

        /// SameContent, remembered for the session.
        bool SameContentCached(SelectedItem const& a, SelectedItem const& b, std::atomic<bool> const& cancel)
        {
            auto key = CacheKey(a) + L"=" + CacheKey(b);
            {
                std::lock_guard guard(Cache().Lock);
                if (auto it = Cache().Same.find(key); it != Cache().Same.end()) return it->second;
            }
            bool same = SameContent(a.Path, b.Path, cancel);
            if (cancel) return false;
            std::lock_guard guard(Cache().Lock);
            Cache().Same[key] = same;
            return same;
        }

        using Files = std::vector<SelectedItem const*>;

        /// All but the one kept of each set of copies.
        std::vector<Suggestion> AllButOne(std::vector<Files> sets, SuggestionPlaces const& places)
        {
            std::vector<Suggestion> found;
            for (auto& same : sets)
            {
                if (same.size() < 2) continue;
                std::sort(same.begin(), same.end(), [&](auto const* a, auto const* b) { return KeepBefore(*a, *b, places); });
                for (std::size_t i = 1; i < same.size(); ++i)
                {
                    Suggestion s;
                    s.Item = *same[i];
                    s.Reason = SuggestionReason::Duplicate;
                    s.Detail = same.front()->Path;
                    found.push_back(std::move(s));
                }
            }
            return found;
        }

        /// Files of one size alike at sixteen places: very likely copies.
        /// One name each per file: a second name frees nothing.
        std::vector<Files> AlikeAmong(Files const& group, std::atomic<bool> const& cancel)
        {
            std::map<std::uint64_t, Files> alike;
            std::set<std::uint64_t> ids;
            for (auto const* item : group)
            {
                if (cancel) return {};
                if (!IsLocal(item->Path)) continue;
                auto id = FileIdOf(item->Path);
                if (id != 0 && !ids.insert(id).second) continue;
                if (auto print = Fingerprint(*item)) alike[print].push_back(item);
            }
            std::vector<Files> sets;
            for (auto& [print, files] : alike)
                if (files.size() >= 2) sets.push_back(std::move(files));
            return sets;
        }

        /// Alike files read all through: the sets of true copies.
        std::vector<Files> SameAmong(Files const& alike, std::atomic<bool> const& cancel)
        {
            std::vector<Files> sets;
            for (auto const* file : alike)
            {
                bool placed = false;
                for (auto& same : sets)
                {
                    if (cancel) return {};
                    if (SameContentCached(*same.front(), *file, cancel))
                    {
                        same.push_back(file);
                        placed = true;
                        break;
                    }
                }
                if (!placed) sets.push_back({ file });
            }
            return sets;
        }

        /// Runs work(i) for i below count on a few threads at once.
        template <typename Work>
        void OnAFewThreads(std::size_t count, std::atomic<bool> const& cancel, Work&& work)
        {
            std::atomic<std::size_t> next{ 0 };
            auto run = [&]
            {
                for (std::size_t i = next++; i < count && !cancel; i = next++) work(i);
            };
            auto threads = std::min<std::size_t>(std::clamp<std::size_t>(std::thread::hardware_concurrency() / 2, 1, 4), count);
            std::vector<std::thread> started;
            for (std::size_t t = 1; t < threads; ++t) started.emplace_back(run);
            run();
            for (auto& thread : started) thread.join();
        }

        /// Copies among the largest files: same size, then alike at sixteen
        /// places, then the same bytes all through. The likely copies are
        /// told to onFound first, in seconds; reading them through takes as
        /// long as the copies are large, and the answer has only those that
        /// pass. A few threads at once, the largest files first.
        void FindCopies(std::vector<SelectedItem> const& large, SuggestionPlaces const& places,
                        std::atomic<bool> const& cancel, std::set<std::wstring> const& skip,
                        std::vector<Suggestion>& found, SuggestionsFound const& onFound)
        {
            std::map<std::uint64_t, Files, std::greater<>> bySize;
            for (auto const& item : large)
                if (item.Size >= MinDuplicate && item.OnDisk > 0) bySize[item.Size].push_back(&item);
            std::vector<Files const*> groups;
            for (auto const& [size, group] : bySize)
                if (group.size() >= 2) groups.push_back(&group);

            auto unlisted = [&](std::vector<Suggestion> copies)
            {
                std::erase_if(copies, [&](Suggestion const& s) { return skip.contains(s.Item.Path); });
                return copies;
            };

            std::mutex lock;
            std::vector<Files> alike;
            OnAFewThreads(groups.size(), cancel, [&](std::size_t i)
            {
                auto sets = AlikeAmong(*groups[i], cancel);
                if (sets.empty()) return;
                auto likely = unlisted(AllButOne(sets, places));
                std::lock_guard guard(lock);
                if (onFound && !likely.empty()) onFound(likely);
                alike.insert(alike.end(), sets.begin(), sets.end());
            });

            OnAFewThreads(alike.size(), cancel, [&](std::size_t i)
            {
                auto copies = unlisted(AllButOne(SameAmong(alike[i], cancel), places));
                std::lock_guard guard(lock);
                found.insert(found.end(), copies.begin(), copies.end());
            });
        }
    }

    SuggestionPlaces SuggestionPlaces::ForThisUser()
    {
        SuggestionPlaces places;
        places.Profile = Known(FOLDERID_Profile);
        places.LocalAppData = Known(FOLDERID_LocalAppData);
        places.RoamingAppData = Known(FOLDERID_RoamingAppData);
        // Not GetTempPath: a packaged app may be given a temp of its own.
        if (!places.LocalAppData.empty()) places.Temp = places.LocalAppData + L"\\Temp";
        places.Downloads = Known(FOLDERID_Downloads);
        for (auto const* id : { &FOLDERID_Windows, &FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86, &FOLDERID_ProgramData })
            if (auto path = Known(*id); !path.empty()) places.System.push_back(path);
        places.Windows = Known(FOLDERID_Windows);
        if (places.Windows.size() >= 3) places.SystemDrive = places.Windows.substr(0, 3);

        // Unity Hub's own folder for editors, and the one its settings name
        // instead: a JSON string in secondaryInstallPath.json.
        if (auto programs = Known(FOLDERID_ProgramFiles); !programs.empty())
            places.UnityEditors.push_back(programs + L"\\Unity\\Hub\\Editor");
        if (!places.RoamingAppData.empty())
        {
            HANDLE file = CreateFileW((places.RoamingAppData + L"\\UnityHub\\secondaryInstallPath.json").c_str(),
                                      GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (file != INVALID_HANDLE_VALUE)
            {
                char buffer[1024]{};
                DWORD read = 0;
                ReadFile(file, buffer, sizeof(buffer) - 1, &read, nullptr);
                CloseHandle(file);
                std::string text(buffer, read);
                auto first = text.find('"'), last = text.rfind('"');
                if (first != std::string::npos && last > first + 1)
                {
                    std::string path;
                    auto inner = text.substr(first + 1, last - first - 1);
                    for (std::size_t i = 0; i < inner.size(); ++i)
                    {
                        if (inner[i] == '\\' && i + 1 < inner.size()) ++i;
                        path.push_back(inner[i]);
                    }
                    int length = MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), nullptr, 0);
                    std::wstring wide(length, L'\0');
                    MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), wide.data(), length);
                    if (!wide.empty()) places.UnityEditors.push_back(Trimmed(wide));
                }
            }
        }
        return places;
    }

    SuggestionDraft DraftSuggestions(SuggestionKind kind, DirTree const& tree, SuggestionPlaces const& places,
                                     std::int64_t now)
    {
        SuggestionDraft draft;
        draft.Kind = kind;
        switch (kind)
        {
        case SuggestionKind::Cleanup: DraftCleanup(draft, tree, places, now); break;
        case SuggestionKind::Duplicates: DraftLarge(draft, tree, places, MinDuplicate); break;
        case SuggestionKind::Old: DraftLarge(draft, tree, places, MinLarge); break;
        case SuggestionKind::Downloads: DraftDownloads(draft, tree, places, now); break;
        case SuggestionKind::Windows: DraftWindows(draft, tree, places, now); break;
        case SuggestionKind::Versions: DraftVersions(draft, tree, places); break;
        // Read from the Recycle Bin itself, not the scan.
        case SuggestionKind::RecycleBin: break;
        }
        return draft;
    }

    std::vector<Suggestion> FinishSuggestions(SuggestionDraft draft, SuggestionPlaces const& places, std::int64_t now,
                                              std::atomic<bool> const& cancel, SuggestionsFound const& onFound)
    {
        auto found = std::move(draft.Found);

        // The files themselves, which the scan sums but does not keep.
        auto listFiles = [&](std::wstring const& folder, auto&& take)
        {
            EnumerateFolder(folder, [&](Entry const& entry)
            {
                if (entry.IsFolder() || entry.IsLink() || entry.OnDisk == 0) return;
                if (auto s = take(entry))
                {
                    s->Item.Path = JoinPath(folder, entry.Name);
                    s->Item.Size = entry.Size;
                    s->Item.OnDisk = entry.OnDisk;
                    s->Item.Modified = entry.Modified;
                    found.push_back(std::move(*s));
                }
            });
        };

        switch (draft.Kind)
        {
        case SuggestionKind::Cleanup:
        {
            for (auto& candidate : draft.Unconfirmed)
                if (HasMarker(ParentPath(candidate.Found.Item.Path), candidate.Marker))
                    found.push_back(std::move(candidate.Found));
            if (draft.ListTemp)
                listFiles(places.Temp, [&](Entry const& entry) -> std::optional<Suggestion>
                {
                    if (entry.Modified >= now - Day) return std::nullopt;
                    return Suggestion{ {}, SuggestionReason::Temp };
                });
            if (draft.ListDownloads)
                listFiles(places.Downloads, [&](Entry const& entry) -> std::optional<Suggestion>
                {
                    if (!IsInstaller(entry.Name) || entry.Modified >= now - OldInstaller) return std::nullopt;
                    return Suggestion{ {}, SuggestionReason::Installer, {}, entry.Modified };
                });
            break;
        }

        case SuggestionKind::Duplicates:
        {
            // Disk images first: they need no reading, so the page has them
            // at once. A copy that is also an old image is listed as the image.
            std::vector<Suggestion> images;
            std::set<std::wstring> listed;
            for (auto const& item : draft.Large)
            {
                if (item.Size < MinLarge || !IsDiskImage(item.Path) || item.Modified >= now - UnusedImage) continue;
                images.push_back({ item, SuggestionReason::DiskImage, {}, item.Modified });
                listed.insert(item.Path);
            }
            if (onFound && !images.empty()) onFound(images);
            found.insert(found.end(), images.begin(), images.end());
            FindCopies(draft.Large, places, cancel, listed, found, onFound);
            break;
        }

        case SuggestionKind::Old:
            for (auto const& item : draft.Large)
            {
                if (item.Modified <= 0 || item.Modified >= now - LongUnchanged || IsDiskImage(item.Path)) continue;
                found.push_back({ item, SuggestionReason::Unchanged, {}, item.Modified });
            }
            break;

        case SuggestionKind::Downloads:
            if (draft.ListOldDownloads)
                listFiles(places.Downloads, [&](Entry const& entry) -> std::optional<Suggestion>
                {
                    if (entry.OnDisk < MinCleanup || entry.Modified >= now - OldDownloadAge) return std::nullopt;
                    return Suggestion{ {}, SuggestionReason::OldDownload, {}, entry.Modified };
                });
            break;

        case SuggestionKind::Windows:
        {
            // Files in the folders the scan found, where they can be read
            // without asking for administrator permission.
            for (auto const& [folder, reason] : draft.ListWindows)
                listFiles(folder, [&, reason = reason](Entry const& entry) -> std::optional<Suggestion>
                {
                    if (entry.OnDisk < MinCleanup) return std::nullopt;
                    if (reason == SuggestionReason::Temp && entry.Modified >= now - Day) return std::nullopt;
                    return Suggestion{ {}, reason };
                });
            // The whole memory, written when Windows crashed.
            if (!places.Windows.empty() && !draft.ListWindows.empty())
            {
                auto dump = places.Windows + L"\\MEMORY.DMP";
                WIN32_FILE_ATTRIBUTE_DATA data{};
                if (GetFileAttributesExW(dump.c_str(), GetFileExInfoStandard, &data))
                {
                    Suggestion s{ {}, SuggestionReason::SystemDump };
                    s.Item.Path = dump;
                    s.Item.Size = s.Item.OnDisk = (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
                    s.Item.Modified = static_cast<std::int64_t>(
                        (static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime);
                    found.push_back(std::move(s));
                }
            }
            break;
        }

        case SuggestionKind::Versions:
        {
            // Unity editors no project found uses; the newest is kept,
            // for the next project. Only when there are projects to ask.
            if (draft.Editors.empty() || draft.UnityProjects.empty()) break;
            std::set<std::wstring> used;
            for (auto const& project : draft.UnityProjects)
            {
                if (cancel) break;
                if (auto editor = EditorOf(project); !editor.empty()) used.insert(editor);
            }
            if (used.empty()) break;
            auto newest = std::max_element(draft.Editors.begin(), draft.Editors.end(), [](auto const& a, auto const& b)
            {
                return ParseVersion(FileName(a.Path)).Parts < ParseVersion(FileName(b.Path)).Parts;
            });
            for (auto it = draft.Editors.begin(); it != draft.Editors.end(); ++it)
            {
                auto name = std::wstring(FileName(it->Path));
                if (it == newest || used.count(name) || it->OnDisk < MinCleanup) continue;
                found.push_back({ *it, SuggestionReason::UnusedEditor, name });
            }
            break;
        }

        case SuggestionKind::RecycleBin:
        {
            // This user's folder in each drive's Recycle Bin.
            auto sid = CurrentUserSid();
            if (sid.empty()) break;
            DWORD drives = GetLogicalDrives();
            for (wchar_t letter = L'A'; letter <= L'Z'; ++letter)
            {
                if (!(drives & (1u << (letter - L'A')))) continue;
                std::wstring root{ letter, L':', L'\\' };
                auto type = GetDriveTypeW(root.c_str());
                if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) continue;
                auto part = RecycledIn(root + L"$Recycle.Bin\\" + sid);
                found.insert(found.end(), part.begin(), part.end());
            }
            break;
        }
        }

        // The most space first.
        std::stable_sort(found.begin(), found.end(),
                         [](Suggestion const& a, Suggestion const& b) { return a.Item.OnDisk > b.Item.OnDisk; });
        return found;
    }

    SuggestionDraft MergeDrafts(SuggestionKind kind, std::vector<SuggestionDraft> drafts)
    {
        SuggestionDraft merged;
        merged.Kind = kind;
        auto append = [](auto& to, auto& from)
        {
            to.insert(to.end(), std::make_move_iterator(from.begin()), std::make_move_iterator(from.end()));
        };
        for (auto& draft : drafts)
        {
            append(merged.Found, draft.Found);
            append(merged.Unconfirmed, draft.Unconfirmed);
            append(merged.Large, draft.Large);
            append(merged.ListWindows, draft.ListWindows);
            append(merged.Editors, draft.Editors);
            append(merged.UnityProjects, draft.UnityProjects);
            merged.ListTemp = merged.ListTemp || draft.ListTemp;
            merged.ListDownloads = merged.ListDownloads || draft.ListDownloads;
            merged.ListOldDownloads = merged.ListOldDownloads || draft.ListOldDownloads;
        }
        return merged;
    }

    std::vector<Suggestion> RecycledIn(std::wstring const& folder)
    {
        // Beside each item, $R...: its $I file. Version 1 holds the old path
        // in 260 characters; version 2, its length first.
        std::vector<Suggestion> found;
        WIN32_FIND_DATAW data{};
        HANDLE find = FindFirstFileExW((folder + L"\\$I*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, 0);
        if (find == INVALID_HANDLE_VALUE) return found;
        do
        {
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring info = data.cFileName;
            HANDLE file = CreateFileW((folder + L"\\" + info).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, 0, nullptr);
            if (file == INVALID_HANDLE_VALUE) continue;
            std::vector<unsigned char> bytes(28 + 2 * 32768);
            DWORD read = 0;
            ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr);
            CloseHandle(file);
            if (read < 24) continue;

            std::int64_t version = 0, size = 0, deleted = 0;
            std::memcpy(&version, bytes.data(), 8);
            std::memcpy(&size, bytes.data() + 8, 8);
            std::memcpy(&deleted, bytes.data() + 16, 8);
            std::wstring original;
            auto text = [&](std::size_t at, std::size_t count)
            {
                for (std::size_t i = 0; i < count && at + 2 * i + 1 < read; ++i)
                {
                    wchar_t c = static_cast<wchar_t>(bytes[at + 2 * i] | (bytes[at + 2 * i + 1] << 8));
                    if (c == 0) break;
                    original.push_back(c);
                }
            };
            if (version == 1) text(24, 260);
            else if (version == 2 && read >= 28)
            {
                std::uint32_t length = 0;
                std::memcpy(&length, bytes.data() + 24, 4);
                text(28, length);
            }
            else continue;

            auto recycled = folder + L"\\$R" + info.substr(2);
            DWORD attributes = GetFileAttributesW(recycled.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES || original.empty()) continue;

            Suggestion s;
            s.Reason = SuggestionReason::Recycled;
            s.Item.Path = recycled;
            s.Item.IsFolder = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            s.Item.Size = s.Item.OnDisk = static_cast<std::uint64_t>(std::max<std::int64_t>(size, 0));
            s.Item.Modified = deleted;
            s.Since = deleted;
            s.Detail = ParentPath(original);
            s.Name = std::wstring(FileName(original));
            found.push_back(std::move(s));
        } while (FindNextFileW(find, &data));
        FindClose(find);
        std::stable_sort(found.begin(), found.end(),
                         [](Suggestion const& a, Suggestion const& b) { return a.Item.OnDisk > b.Item.OnDisk; });
        return found;
    }

    std::vector<Suggestion> Suggest(SuggestionKind kind, DirTree const& tree, SuggestionPlaces const& places,
                                    std::int64_t now)
    {
        std::atomic<bool> cancel{ false };
        return FinishSuggestions(DraftSuggestions(kind, tree, places, now), places, now, cancel);
    }

    bool SameContent(std::wstring const& a, std::wstring const& b, std::atomic<bool> const& cancel)
    {
        auto open = [](std::wstring const& path)
        {
            return CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        };
        HANDLE first = open(a);
        if (first == INVALID_HANDLE_VALUE) return false;
        HANDLE second = open(b);
        if (second == INVALID_HANDLE_VALUE)
        {
            CloseHandle(first);
            return false;
        }

        bool same = false;
        LARGE_INTEGER sizeA{}, sizeB{};
        if (GetFileSizeEx(first, &sizeA) && GetFileSizeEx(second, &sizeB) && sizeA.QuadPart == sizeB.QuadPart)
        {
            constexpr DWORD Chunk = 1u << 20;
            std::vector<char> bufferA(Chunk), bufferB(Chunk);
            same = true;
            while (same && !cancel)
            {
                DWORD readA = 0, readB = 0;
                if (!ReadFile(first, bufferA.data(), Chunk, &readA, nullptr) ||
                    !ReadFile(second, bufferB.data(), Chunk, &readB, nullptr) || readA != readB)
                {
                    same = false;
                    break;
                }
                if (readA == 0) break;
                same = std::memcmp(bufferA.data(), bufferB.data(), readA) == 0;
            }
            if (cancel) same = false;
        }
        CloseHandle(first);
        CloseHandle(second);
        return same;
    }
}

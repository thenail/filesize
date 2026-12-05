#include "Test.h"
#include "DeleteGuard.h"

using namespace FileSize::Core;

namespace
{
    ProtectedFolders Sample()
    {
        ProtectedFolders folders;
        folders.Sealed = { L"C:\\Windows" };
        folders.Kept = { L"C:\\Program Files", L"C:\\Users", L"C:\\Users\\kim", L"C:\\Users\\kim\\AppData\\Local" };
        folders.Careful = { L"C:\\Program Files", L"C:\\Users\\kim\\AppData\\Local" };
        return folders;
    }
}

TEST(DrivesAndWindowsAreNeverDeleted)
{
    auto folders = Sample();
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"C:\\", folders));
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"D:", folders));
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"C:\\Windows", folders));
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"c:\\windows\\System32\\drivers", folders));
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"\\\\server\\share", folders));
}

TEST(FoldersWindowsNeedsAreKeptButTheirContentsAreNot)
{
    auto folders = Sample();
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"C:\\Users", folders));
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"C:\\Users\\kim\\", folders));
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"C:\\Users\\kim\\AppData", folders));
    CHECK_EQ(DeleteRisk::Fine, AssessDelete(L"C:\\Users\\kim\\Videos\\holiday.mp4", folders));
    CHECK_EQ(DeleteRisk::Fine, AssessDelete(L"C:\\Users\\kim\\Downloads", folders));
}

TEST(WhatWindowsLeavesMayGoButNotItsFolders)
{
    auto folders = Sample();
    folders.Leftovers = { L"C:\\Windows\\SoftwareDistribution\\Download" };
    folders.LeftoverFiles = { L"C:\\Windows\\MEMORY.DMP" };
    CHECK_EQ(DeleteRisk::Fine, AssessDelete(L"C:\\Windows\\SoftwareDistribution\\Download\\abc123", folders));
    CHECK_EQ(DeleteRisk::Fine, AssessDelete(L"c:\\windows\\memory.dmp", folders));
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"C:\\Windows\\SoftwareDistribution\\Download", folders));
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"C:\\Windows\\SoftwareDistribution", folders));
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"C:\\Windows\\SoftwareDistribution\\Downloads2", folders));
}

TEST(ProgramsAndAppDataAskForCare)
{
    auto folders = Sample();
    CHECK_EQ(DeleteRisk::Caution, AssessDelete(L"C:\\Program Files\\Old App", folders));
    CHECK_EQ(DeleteRisk::Caution, AssessDelete(L"C:\\Users\\kim\\AppData\\Local\\Temp\\x.tmp", folders));
}

TEST(TheDrivesOwnSystemFoldersAreRefused)
{
    auto folders = Sample();
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"D:\\System Volume Information", folders));
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"C:\\$Recycle.Bin\\S-1-5-21", folders));
    CHECK_EQ(DeleteRisk::Refused, AssessDelete(L"C:\\pagefile.sys", folders));
    CHECK_EQ(DeleteRisk::Fine, AssessDelete(L"C:\\Games\\pagefile.sys", folders));
}

TEST(NamesThatOnlyStartTheSameAreNotInside)
{
    auto folders = Sample();
    CHECK_EQ(DeleteRisk::Fine, AssessDelete(L"C:\\WindowsOld", folders));
    CHECK_EQ(DeleteRisk::Fine, AssessDelete(L"C:\\Program Files Backup", folders));
}

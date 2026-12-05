#include "Test.h"
#include <cstdio>
#include <cstdlib>

int main()
{
    int failed = 0;

    // FILESIZE_TESTS_VERBOSE=1: each test's name before it runs, to find
    // the one that crashes.
    char* flag = nullptr;
    std::size_t length = 0;
    bool verbose = _dupenv_s(&flag, &length, "FILESIZE_TESTS_VERBOSE") == 0 && flag != nullptr;
    std::free(flag);

    for (auto const& test : Test::Registry())
    {
        if (verbose)
        {
            std::printf("RUN   %s\n", test.Name);
            std::fflush(stdout);
        }
        try
        {
            test.Body();
        }
        catch (Test::Failure const& failure)
        {
            ++failed;
            std::printf("FAIL  %s\n      %s\n", test.Name, failure.Message.c_str());
        }
        catch (std::exception const& ex)
        {
            ++failed;
            std::printf("FAIL  %s\n      threw: %s\n", test.Name, ex.what());
        }
    }

    std::printf("\n%zu tests, %d failed\n", Test::Registry().size(), failed);
    return failed;
}

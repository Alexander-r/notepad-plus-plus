// What upstream's tests use of Microsoft's test framework, with GoogleTest
#pragma once

#include <gtest/gtest.h>

#include <cstring>

namespace Microsoft::VisualStudio::CppUnitTestFramework {
    struct Assert {
        static void IsTrue(bool condition) { EXPECT_TRUE(condition); }
    };
}

// The class is what the tests derive from. They follow it, and are not in it as with Microsoft's.
#define TEST_CLASS(name) struct name : testing::Test

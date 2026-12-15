#include <gtest/gtest.h>
#include "LoginServer/LoginThrottle.h"

namespace {

LoginThrottle::Limits testLimits()
{
    LoginThrottle::Limits limits;
    limits.attemptsPerAddress = 3;
    limits.addressWindowMs = 60000;
    limits.failuresPerAccount = 2;
    limits.accountWindowMs = 600000;
    limits.checksPerSecond = 0;
    return limits;
}

}  // namespace

TEST(LoginThrottleTest, AddressIsLimitedWithinItsWindow) {
    LoginThrottle throttle(testLimits());
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(LoginThrottle::Verdict::Allow, throttle.tryAttempt(1, "a", 1000));
    }
    EXPECT_EQ(LoginThrottle::Verdict::AddressLimited, throttle.tryAttempt(1, "a", 1000));
    // Another address is not affected.
    EXPECT_EQ(LoginThrottle::Verdict::Allow, throttle.tryAttempt(2, "a", 1000));
    // Once the window has passed, the address may try again.
    EXPECT_EQ(LoginThrottle::Verdict::Allow, throttle.tryAttempt(1, "a", 61000));
}

TEST(LoginThrottleTest, AccountLocksAfterWrongPasswordsFromAnyAddress) {
    LoginThrottle throttle(testLimits());
    throttle.recordFailure("Han", 0);
    EXPECT_EQ(LoginThrottle::Verdict::Allow, throttle.tryAttempt(5, "han", 10));
    throttle.recordFailure("HAN", 10);
    EXPECT_EQ(LoginThrottle::Verdict::AccountLocked, throttle.tryAttempt(6, "han", 20));
    EXPECT_EQ(LoginThrottle::Verdict::Allow, throttle.tryAttempt(6, "leia", 20));
    EXPECT_EQ(LoginThrottle::Verdict::Allow, throttle.tryAttempt(6, "han", 600001));
}

TEST(LoginThrottleTest, RightPasswordClearsFailures) {
    LoginThrottle throttle(testLimits());
    throttle.recordFailure("han", 0);
    throttle.recordSuccess("han");
    throttle.recordFailure("han", 1);
    EXPECT_EQ(LoginThrottle::Verdict::Allow, throttle.tryAttempt(1, "han", 2));
}

TEST(LoginThrottleTest, ServerWideChecksPerSecond) {
    LoginThrottle::Limits limits = testLimits();
    limits.attemptsPerAddress = 0;
    limits.checksPerSecond = 2;
    LoginThrottle throttle(limits);
    EXPECT_EQ(LoginThrottle::Verdict::Allow, throttle.tryAttempt(1, "a", 5000));
    EXPECT_EQ(LoginThrottle::Verdict::Allow, throttle.tryAttempt(2, "b", 5100));
    EXPECT_EQ(LoginThrottle::Verdict::Busy, throttle.tryAttempt(3, "c", 5900));
    EXPECT_EQ(LoginThrottle::Verdict::Allow, throttle.tryAttempt(3, "c", 6000));
}

TEST(LoginThrottleTest, RefusedAttemptsAreNotRemembered) {
    LoginThrottle::Limits limits = testLimits();
    limits.checksPerSecond = 1;
    LoginThrottle throttle(limits);
    EXPECT_EQ(LoginThrottle::Verdict::Allow, throttle.tryAttempt(1, "a", 0));
    for (uint32_t address = 2; address < 1000; ++address) {
        EXPECT_EQ(LoginThrottle::Verdict::Busy, throttle.tryAttempt(address, "a", 10));
    }
    EXPECT_EQ(1u, throttle.trackedAddresses());
}

TEST(LoginThrottleTest, PruneForgetsOldEntries) {
    LoginThrottle throttle(testLimits());
    throttle.tryAttempt(1, "a", 0);
    throttle.recordFailure("a", 0);
    throttle.prune(30000);
    EXPECT_EQ(1u, throttle.trackedAddresses());
    EXPECT_EQ(1u, throttle.trackedAccounts());
    throttle.prune(600000);
    EXPECT_EQ(0u, throttle.trackedAddresses());
    EXPECT_EQ(0u, throttle.trackedAccounts());
}

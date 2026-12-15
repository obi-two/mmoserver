/*
---------------------------------------------------------------------------------------
This source file is part of SWG:ANH (Star Wars Galaxies - A New Hope - Server Emulator)

For more information, visit http://www.swganh.com

Copyright (c) 2006 - 2010 The SWG:ANH Team
---------------------------------------------------------------------------------------
Use of this source code is governed by the GPL v3 license that can be found
in the COPYING file or at http://www.gnu.org/licenses/gpl-3.0.html

This library is free software; you can redistribute it and/or
modify it under the terms of the GNU Lesser General Public
License as published by the Free Software Foundation; either
version 2.1 of the License, or (at your option) any later version.

This library is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
Lesser General Public License for more details.

You should have received a copy of the GNU Lesser General Public
License along with this library; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
---------------------------------------------------------------------------------------
*/


#ifndef MMOSERVER_LOGINSERVER_LOGINTHROTTLE_H
#define MMOSERVER_LOGINSERVER_LOGINTHROTTLE_H

#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>

// Limits login attempts before they reach the database and the password
// check. Each check costs about 64 MB and tens of milliseconds (Argon2id),
// so a flood of logins could otherwise stall or crash the LoginServer.
//
// Three limits, checked in this order:
// - an account with too many wrong passwords is locked for a while;
// - one address may try only so many logins per window;
// - the whole server admits only so many password checks per second.
//
// Only admitted attempts are remembered, so memory stays small however many
// attempts are refused.
class LoginThrottle
{
public:
    struct Limits
    {
        uint32_t attemptsPerAddress = 5;        // logins per address ...
        uint64_t addressWindowMs = 60 * 1000;   // ... in this window
        uint32_t failuresPerAccount = 10;       // wrong passwords per account ...
        uint64_t accountWindowMs = 15 * 60 * 1000; // ... before a lock this long
        uint32_t checksPerSecond = 10;          // whole server; 0: no limit
    };

    enum class Verdict
    {
        Allow,
        AddressLimited,
        AccountLocked,
        Busy
    };

    LoginThrottle() = default;
    explicit LoginThrottle(const Limits& limits) : mLimits(limits) {}

    void setLimits(const Limits& limits) { mLimits = limits; }
    const Limits& limits() const { return mLimits; }

    // Whether a login from this address for this username (empty for a
    // session-key login) may go ahead now. An allowed attempt is counted.
    Verdict tryAttempt(uint32_t address, const std::string& username, uint64_t nowMs);

    // The password was wrong / right.
    void recordFailure(const std::string& username, uint64_t nowMs);
    void recordSuccess(const std::string& username);

    // Forgets what no limit needs any more. Call now and then.
    void prune(uint64_t nowMs);

    size_t trackedAddresses() const { return mAddresses.size(); }
    size_t trackedAccounts() const { return mAccounts.size(); }

    static const char* describe(Verdict verdict);

private:
    struct AccountFailures
    {
        uint32_t count = 0;
        uint64_t firstMs = 0;   // start of the current window
    };

    static std::string key(const std::string& username);
    bool accountLocked(const std::string& name, uint64_t nowMs) const;

    Limits mLimits;
    std::unordered_map<uint32_t, std::deque<uint64_t>> mAddresses;
    std::unordered_map<std::string, AccountFailures> mAccounts;
    uint64_t mSecondStartMs = 0;
    uint32_t mChecksThisSecond = 0;
};

#endif // MMOSERVER_LOGINSERVER_LOGINTHROTTLE_H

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


#include "LoginServer/LoginThrottle.h"

#include <algorithm>
#include <cctype>

std::string LoginThrottle::key(const std::string& username)
{
    // Usernames are matched without regard to case by the database.
    std::string name(username);
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return name;
}

bool LoginThrottle::accountLocked(const std::string& name, uint64_t nowMs) const
{
    auto it = mAccounts.find(name);
    return it != mAccounts.end()
        && it->second.count >= mLimits.failuresPerAccount
        && nowMs - it->second.firstMs < mLimits.accountWindowMs;
}

LoginThrottle::Verdict LoginThrottle::tryAttempt(uint32_t address, const std::string& username, uint64_t nowMs)
{
    const std::string name = key(username);
    if (!name.empty() && mLimits.failuresPerAccount && accountLocked(name, nowMs)) {
        return Verdict::AccountLocked;
    }

    std::deque<uint64_t>* recent = nullptr;
    if (mLimits.attemptsPerAddress) {
        auto it = mAddresses.find(address);
        if (it != mAddresses.end()) {
            recent = &it->second;
            while (!recent->empty() && nowMs - recent->front() >= mLimits.addressWindowMs) {
                recent->pop_front();
            }
            if (recent->size() >= mLimits.attemptsPerAddress) {
                return Verdict::AddressLimited;
            }
        }
    }

    if (mLimits.checksPerSecond) {
        if (nowMs - mSecondStartMs >= 1000) {
            mSecondStartMs = nowMs;
            mChecksThisSecond = 0;
        }
        if (mChecksThisSecond >= mLimits.checksPerSecond) {
            return Verdict::Busy;
        }
        ++mChecksThisSecond;
    }

    if (mLimits.attemptsPerAddress) {
        if (!recent) {
            recent = &mAddresses[address];
        }
        recent->push_back(nowMs);
    }
    return Verdict::Allow;
}

void LoginThrottle::recordFailure(const std::string& username, uint64_t nowMs)
{
    const std::string name = key(username);
    if (name.empty() || !mLimits.failuresPerAccount) {
        return;
    }
    AccountFailures& failures = mAccounts[name];
    if (failures.count == 0 || nowMs - failures.firstMs >= mLimits.accountWindowMs) {
        failures.count = 0;
        failures.firstMs = nowMs;
    }
    ++failures.count;
}

void LoginThrottle::recordSuccess(const std::string& username)
{
    mAccounts.erase(key(username));
}

void LoginThrottle::prune(uint64_t nowMs)
{
    for (auto it = mAddresses.begin(); it != mAddresses.end();) {
        std::deque<uint64_t>& recent = it->second;
        while (!recent.empty() && nowMs - recent.front() >= mLimits.addressWindowMs) {
            recent.pop_front();
        }
        it = recent.empty() ? mAddresses.erase(it) : std::next(it);
    }
    for (auto it = mAccounts.begin(); it != mAccounts.end();) {
        it = nowMs - it->second.firstMs >= mLimits.accountWindowMs ? mAccounts.erase(it) : std::next(it);
    }
}

const char* LoginThrottle::describe(Verdict verdict)
{
    switch (verdict) {
    case Verdict::Allow: return "allowed";
    case Verdict::AddressLimited: return "too many logins from this address";
    case Verdict::AccountLocked: return "account locked after wrong passwords";
    case Verdict::Busy: return "server busy";
    }
    return "?";
}

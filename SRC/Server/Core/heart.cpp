#include "stdafx.h"

#include "heart.h"
#include "HeartTiming.hpp"

#include <chrono>
#include <thread>

extern volatile int num_events_called;

LPHEART heart_new(int opt_usec, HEARTFUNC func)
{
	LPHEART ht;

	if (!func || opt_usec <= 0 || opt_usec > 1000000)
	{
		LOG_ERROR("invalid heartbeat callback or interval ({})", opt_usec);
		return nullptr;
	}

	CREATE(ht, HEART, 1);

	const auto now = std::chrono::steady_clock::now();

	ht->func = func;
	ht->opt_time = std::chrono::microseconds(opt_usec);
	ht->passes_per_sec = 1000000 / opt_usec;
	ht->last_time = now;
	ht->before_sleep = now;
	ht->pulse = 0;
	return (ht);
}

int heart_idle(LPHEART ht)
{
    auto now=auriga::heart_timing::Clock::now();
    ht->before_sleep=now;
    auto plan=auriga::heart_timing::Advance(ht->last_time,now,ht->opt_time,30*ht->passes_per_sec);
    while(!plan.pulses) {
        std::this_thread::sleep_until(ht->last_time+ht->opt_time);
        now=auriga::heart_timing::Clock::now();
        plan=auriga::heart_timing::Advance(ht->last_time,now,ht->opt_time,30*ht->passes_per_sec);
    }
    ht->last_time=plan.boundary;
    if(plan.dropped)
        LOG_ERROR("losing {} seconds. (lag occured)",plan.dropped/ht->passes_per_sec);
    return plan.pulses;
}

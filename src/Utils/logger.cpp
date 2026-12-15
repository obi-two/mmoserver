#include "logger.h"

#include <fstream>

#include <boost/log/core.hpp>
#include <boost/log/sinks/sync_frontend.hpp>
#include <boost/log/sources/global_logger_storage.hpp>
#include <boost/log/sinks/text_ostream_backend.hpp>
#include <boost/core/null_deleter.hpp>
#include <boost/log/expressions/message.hpp>
#include <boost/log/utility/formatting_ostream.hpp>

#include <chrono>
#include <ctime>
#include <iomanip>

logger::logger_type& logger::get()
{
	return boost::log::sources::aux::logger_singleton<logger>::get();
}

logger::logger_type logger::construct_logger()
{
	auto core = boost::log::core::get();
	auto backend = boost::make_shared<boost::log::sinks::text_ostream_backend>();

	backend->add_stream(boost::shared_ptr<std::ostream>(&std::clog, boost::null_deleter()));
	// Appended to, not replaced: every server in a bin directory writes this
	// file, and logrotate truncates it in place (copytruncate).
	backend->add_stream(boost::make_shared<std::ofstream>("logs/swganh.log", std::ios::app));

	backend->auto_flush(true);

	auto sink = boost::make_shared<boost::log::sinks::synchronous_sink<boost::log::sinks::text_ostream_backend>>(backend);

	// Each line starts with the local time (HH:MM:SS.mmm), so a gap or the
	// order of events across the servers' logs can be read afterwards.
	sink->set_formatter([](boost::log::record_view const& rec, boost::log::formatting_ostream& strm) {
		auto now = std::chrono::system_clock::now();
		std::time_t t = std::chrono::system_clock::to_time_t(now);
		auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
		std::tm tm{};
#ifdef _WIN32
		localtime_s(&tm, &t);
#else
		localtime_r(&t, &tm);
#endif
		char stamp[16];
		std::strftime(stamp, sizeof(stamp), "%H:%M:%S", &tm);
		strm << stamp << '.' << std::setw(3) << std::setfill('0') << ms << ' '
			<< rec[boost::log::expressions::smessage];
	});

	core->add_sink(sink);

	return logger_type();
}


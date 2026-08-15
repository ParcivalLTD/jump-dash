#include <cstdio>
#include <string>

#include "game/app.h"
#include "telemetry/clock.h"

int main(int argc, char* argv[]) {
  // Pin the timestamp epoch before anything else runs.
  jd::epoch();

  jd::Options options;
  std::string error;
  if (!jd::parse_args(argc, argv, &options, &error)) {
    std::fprintf(stderr, "%s\n\n", error.c_str());
    jd::print_usage();
    return 2;
  }
  if (options.help) {
    jd::print_usage();
    return 0;
  }

  jd::App app;
  if (!app.init(options, &error)) {
    std::fprintf(stderr, "startup failed: %s\n", error.c_str());
    app.shutdown();
    return 1;
  }

  const int rc = app.run();
  app.shutdown();
  return rc;
}

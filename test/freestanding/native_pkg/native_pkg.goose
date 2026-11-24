// A fixture package with a native part: the freestanding profile refuses
// to link it (test/freestanding/run.py --profile).
namespace native_pkg;

extern fn native_pkg_double(x: i32) -> i32;

fn twice(x: i32) -> i32 { return native_pkg_double(x); }

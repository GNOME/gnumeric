#!/usr/bin/perl -w
# -----------------------------------------------------------------------------

use strict;
use lib ($0 =~ m|^(.*/)| ? $1 : ".");
use GnumericTest;

&message ("Check the Gnumeric expression parser.");

my $tester = "$top_builddir/test/test-parser";
&GnumericTest::report_skip ("test-parser has not been built")
    unless -x $tester;

&test_command ($tester, sub {
    # The C test emits TAP.  It must at least claim some tests and not
    # report any failures.
    return 0 unless /^1\.\.\d+/m;
    return 0 if /^not ok\b/m;
    return 1;
});

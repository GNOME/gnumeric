#!/usr/bin/perl -w
# -----------------------------------------------------------------------------
# Usage: t2008-dependent.pl [--valgrind]
# -----------------------------------------------------------------------------

use strict;
use lib ($0 =~ m|^(.*/)| ? $1 : ".");
use GnumericTest;

my $valgrind = 0;

foreach my $arg (@ARGV) {
    $valgrind = 1 if $arg eq '--valgrind';
}

&message ("Check dependency tracking.");

my $tester = "$top_builddir/test/test-dependent";
&GnumericTest::report_skip ("test-dependent has not been built")
    unless -x $tester;

if ($valgrind) {
    # The C test returns non-zero if any test fails, so the exit status
    # is enough here.
    &test_valgrind ("$tester", 1);
} else {
    &test_command ($tester, sub {
        # The C test emits TAP.  It must at least claim some tests and not
        # report any failures.
        return 0 unless /^1\.\.\d+/m;
        return 0 if /^not ok\b/m;
        return 1;
    });
}

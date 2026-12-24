#!/usr/bin/perl -w
# -----------------------------------------------------------------------------
# Drive the real GUI with the scripts in test/gui/*.script (see
# src/gui-debug.c for the script language) on a virtual X display, and compare
# the workbook each script saves against test/gui/NAME.ref.gnumeric using
# ssdiff.
#
# Usage: t4000-gui-scripts.pl [--update] [--valgrind] [--insanity] [--backend=NAME] [name...]
#   --update  Replace the reference files with the new results.  Look at them
#             before you commit them.
#   --valgrind  Run gnumeric under valgrind and fail on any valgrind error.
#   --insanity  Skip the sanity checks of the harness itself.  Use this
#             while working on the harness, where a broken harness would
#             otherwise waste a run on every mistake.
#   --backend=xvfb|xephyr  Force the virtual display backend instead of
#             trying Xvfb and then Xephyr.

use strict;
use lib ($0 =~ m|^(.*/)| ? $1 : ".");
use GnumericTest;
use Cwd;
use File::Temp qw(tempdir);
use File::Copy qw(copy);

my $update = 0;
my $valgrind = 0;
my $insanity = 0;
my $backend;			# undef: whichever works
my @only;
foreach my $arg (@ARGV) {
    if ($arg eq '--update') { $update = 1; }
    elsif ($arg eq '--valgrind') { $valgrind = 1; }
    elsif ($arg eq '--insanity') { $insanity = 1; }
    elsif ($arg =~ /^--backend=(.*)$/) {
	$backend = $1;
	die "Use --backend=xvfb or --backend=xephyr.\n"
	    unless $backend eq 'xvfb' || $backend eq 'xephyr';
    }
    elsif ($arg eq '--backend') {
	die "Use --backend=xvfb or --backend=xephyr.\n";
    }
    else { push @only, $arg; }
}

&message ("GUI scripts on a virtual display.");

&GnumericTest::report_skip ("GUI tests skipped during distcheck")
    if $q_distcheck;

# -----------------------------------------------------------------------------
# Virtual display: the backend named by --backend, or Xvfb, or Xephyr when
# that does not work.  Skips the test when there is no way to get a display.

&start_virtual_display ($backend);

my $tmp = tempdir ('gnm-gui-test-XXXXXX', TMPDIR => 1, CLEANUP => 1);

# Keep the environment free of the user's settings.
$ENV{'GSETTINGS_BACKEND'} = 'memory';
$ENV{'HOME'} = $tmp;
foreach my $x ('CONFIG', 'CACHE', 'DATA') {
    $ENV{"XDG_${x}_HOME"} = "$tmp/xdg-" . lc $x;
}
$ENV{'GTK_IM_MODULE'} = 'gtk-im-context-simple';
$ENV{'NO_AT_BRIDGE'} = '1';
$ENV{'GNM_DEBUG'} = 'gui-test';
$ENV{'GNM_GUI_TEST_TIMEOUT'} = $valgrind ? 300 : 60;

# -----------------------------------------------------------------------------
# Valgrind, when requested.  test_valgrind treats a non-zero exit status
# as a failure of its own, so the sanity checks below, which expect
# gnumeric to fail, stay outside valgrind.

if ($valgrind) {
    my $valhelp = `valgrind --help 2>&1`;
    &GnumericTest::report_skip ("Valgrind is not available")
	unless defined $valhelp && $valhelp =~ /log-file/;
}

# -----------------------------------------------------------------------------

sub run_script {
    my ($script, $dir, $use_valgrind) = @_;
    mkdir $dir or die "mkdir $dir: $!\n";
    local $ENV{'GNM_GUI_TEST_SCRIPT'} = make_absolute ($script);

    if ($valgrind && $use_valgrind) {
	# Run in the script's directory, but leave PWD alone so that
	# make_absolute keeps working.
	my $cwd = Cwd::getcwd ();
	chdir $dir or die "chdir $dir: $!\n";
	my $err = eval {
	    &test_valgrind (make_absolute ($gnumeric) . " --no-splash", 1, 1);
	};
	my $died = $@;
	chdir $cwd or die "chdir $cwd: $!\n";
	die $died if $died ne '';
	die "Valgrind errors\n" if $err;
	return (0, "");
    }

    my $cmd = "cd $dir && " . make_absolute ($gnumeric) . " --no-splash 2>&1";
    my $output = `$cmd`;
    return ($?, $output);
}

# Run CODE as a subtest (honouring --subtests), counting failures.
my $nbad = 0;
my $ngood = 0;
sub check {
    my ($name, $code) = @_;
    return unless &subtest ($name);
    print STDERR "$name...\n";
    eval { $code->(); };
    if ($@) {
	print STDERR "FAIL: $@";
	$nbad++;
    } else {
	$ngood++;
    }
}

# -----------------------------------------------------------------------------

sub sanity_checks {
    print STDERR "Running sanity checks...\n";

    &check ("* failure is detected", sub {
	my $s = "$tmp/bad.script";
	&GnumericTest::write_file ($s, "Click A1\nPress 1 [Return]\nExpect A1 99\n");
	my ($err, $out) = &run_script ($s, "$tmp/bad");
	die "A failing Expect did not make gnumeric fail\n" if $err == 0;
	die "Unexpected failure mode [$err]:\n$out\n"
	    unless ($err >> 8) == 1 && $out =~ /expected "99", got "1"/;
    });


    &check ("* unknown key name is an error", sub {
	my $s = "$tmp/typo.script";
	&GnumericTest::write_file ($s, "Click A1\nPress 1 [Enter]\n");
	my ($err, $out) = &run_script ($s, "$tmp/typo");
	die "A bad key name did not make gnumeric fail\n" if $err == 0;
	die "Unexpected failure mode [$err]:\n$out\n"
	    unless ($err >> 8) == 1 && $out =~ /Unknown key \[Enter\]/;
    });

    &check ("* unterminated string is an error", sub {
	my $s = "$tmp/unterminated.script";
	&GnumericTest::write_file ($s, "Click A1\nPress \"abc [Return]\n");
	my ($err, $out) = &run_script ($s, "$tmp/unterminated");
	die "An unterminated string did not make gnumeric fail\n" if $err == 0;
	die "Unexpected failure mode [$err]:\n$out\n"
	    unless ($err >> 8) == 1 && $out =~ /Unterminated quoted string/;
    });

    # Scripts that must fail, and how.  The text is the script, the pattern is
    # what the failure message must match.  Failures that a script can expect
    # belong in test/gui/harness.script instead.
    my @must_fail = (
	[ 'a button still held at the end',
	  "Click[down] A1\n",
	  qr/ended with mouse button 1 held/ ],
	[ 'ExpectFail Verify without a failure',
	  "Click A1\nExpectFail Start\nExpectFail Verify\n",
	  qr/ExpectFail Verify: no failure happened/ ],
	[ 'ExpectFail Verify without a Start',
	  "Click A1\nExpectFail Verify\n",
	  qr/ExpectFail Verify without an ExpectFail Start/ ],
	[ 'ExpectFail region not stopped',
	  "Click A1\nExpectFail Start\n",
	  qr/ExpectFail was not stopped/ ],
	);
    my $nfail = 0;
    foreach my $t (@must_fail) {
	my ($what, $script, $re) = @$t;
	my $n = ++$nfail;
	&check ("* must fail: $what", sub {
	    my $s = "$tmp/mustfail$n.script";
	    &GnumericTest::write_file ($s, $script);
	    my ($err, $out) = &run_script ($s, "$tmp/mustfail$n");
	    die "The script did not make gnumeric fail\n" if $err == 0;
	    die "Unexpected failure mode [$err]:\n$out\n"
		unless ($err >> 8) == 1 && $out =~ $re;
		});
    }

    print STDERR "\n";
}

# -----------------------------------------------------------------------------

# Check the checker
# A harness that cannot say no is worthless.
if ($insanity) {
    print STDERR "Skipping sanity checks...\n\n";
} else {
    &sanity_checks ();
}

my @scripts = sort glob (&make_absolute ("$topsrc/test/gui") . "/*.script");
&GnumericTest::report_skip ("No scripts") unless @scripts;

print STDERR "Running test scripts...\n";
foreach my $script (@scripts) {
    my ($name) = $script =~ m{([^/]+)\.script$};
    next if @only && !grep { $_ eq $name } @only;

    &check ("* $name", sub {
	my $dir = "$tmp/run-$name";
	my ($err, $out) = &run_script ($script, $dir, 1);
	if ($err) {
	    &GnumericTest::dump_indented ($out);
	    die "gnumeric failed [$err]\n";
	}

	my $result = "$dir/out.gnumeric";
	die "The script did not save out.gnumeric\n" unless -r $result;

	my $ref = "$topsrc/test/gui/$name.ref.gnumeric";
	if ($update) {
	    copy ($result, $ref) or die "Cannot write $ref: $!\n";
	    print STDERR "Updated $ref\n";
	    return;
	}

	die "Missing reference $ref (run with --update)\n" unless -r $ref;
	my $diff = `$ssdiff --xml $ref $result 2>&1`;
	my $derr = $?;
	if ($derr) {
	    &GnumericTest::dump_indented ($diff);
	    die "Result differs from reference [$derr]\n";
	}
    });
}

exit 1 if $nbad;
&GnumericTest::report_skip ("Nothing selected") unless $ngood;
print STDERR "Pass\n";

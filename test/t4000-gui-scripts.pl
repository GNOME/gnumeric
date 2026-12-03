#!/usr/bin/perl -w
# -----------------------------------------------------------------------------
# Drive the real GUI with the scripts in test/gui/*.script (see
# src/gui-debug.c for the script language) on a virtual X display, and compare
# the workbook each script saves against test/gui/NAME.ref.gnumeric using
# ssdiff.
#
# Usage: t4000-gui-scripts.pl [--update] [name...]
#   --update  Replace the reference files with the new results.  Look at them
#             before you commit them.

use strict;
use lib ($0 =~ m|^(.*/)| ? $1 : ".");
use GnumericTest;
use File::Temp qw(tempdir);
use File::Copy qw(copy);

my $update = 0;
my @only;
foreach my $arg (@ARGV) {
    if ($arg eq '--update') { $update = 1; } else { push @only, $arg; }
}

&message ("GUI scripts on a virtual display.");

# -----------------------------------------------------------------------------
# Virtual display: Xvfb, or Xephyr when that does not work.  Skips the test
# when there is no way to get a display.

&start_virtual_display ();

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
$ENV{'GNM_GUI_TEST_TIMEOUT'} = 60;

# -----------------------------------------------------------------------------

sub run_script {
    my ($script, $dir) = @_;
    mkdir $dir or die "mkdir $dir: $!\n";
    local $ENV{'GNM_GUI_TEST_SCRIPT'} = make_absolute ($script);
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
# First: does a failing script fail?  A harness that cannot say no is worthless.

{
    &check ("failure is detected", sub {
	my $s = "$tmp/bad.script";
	&GnumericTest::write_file ($s, "Click A1\nPress 1 [Return]\nExpect A1 99\n");
	my ($err, $out) = &run_script ($s, "$tmp/bad");
	die "A failing Expect did not make gnumeric fail\n" if $err == 0;
	die "Unexpected failure mode [$err]:\n$out\n"
	    unless ($err >> 8) == 1 && $out =~ /expected "99", got "1"/;
    });
}

&check ("unknown key name is an error", sub {
    my $s = "$tmp/typo.script";
    &GnumericTest::write_file ($s, "Click A1\nPress 1 [Enter]\n");
    my ($err, $out) = &run_script ($s, "$tmp/typo");
    die "A bad key name did not make gnumeric fail\n" if $err == 0;
    die "Unexpected failure mode [$err]:\n$out\n"
	unless ($err >> 8) == 1 && $out =~ /Unknown key \[Enter\]/;
});

&check ("unterminated string is an error", sub {
    my $s = "$tmp/unterminated.script";
    &GnumericTest::write_file ($s, "Click A1\nPress \"abc [Return]\n");
    my ($err, $out) = &run_script ($s, "$tmp/unterminated");
    die "An unterminated string did not make gnumeric fail\n" if $err == 0;
    die "Unexpected failure mode [$err]:\n$out\n"
	unless ($err >> 8) == 1 && $out =~ /Unterminated quoted string/;
});

# Scripts that must fail, and how.  The text is the script, the pattern is
# what the failure message must match.
my @must_fail = (
    [ 'a button still held at the end',
      "Click[down] A1\n",
      qr/ended with mouse button 1 held/ ],
    [ 'releasing a button that is not held',
      "Click[up] A1\n",
      qr/No button is held/ ],
    [ 'unknown click option',
      "Click[sideways] A1\n",
      qr/Unknown option \[sideways\]/ ],
    [ 'unknown target',
      "Click no-such-action\n",
      qr/No such action: no-such-action/ ],
    [ 'unknown sheet tab',
      "Click tab Nope\n",
      qr/No tab Nope/ ],
    [ 'expect compares the whole text',
      "Click A1\nPress hello world [Return]\nExpect A1 \"hello world\"\n",
      qr/expected "hello world", got "helloworld"/ ],
);
my $nfail = 0;
foreach my $t (@must_fail) {
    my ($what, $script, $re) = @$t;
    my $n = ++$nfail;
    &check ("must fail: $what", sub {
	my $s = "$tmp/mustfail$n.script";
	&GnumericTest::write_file ($s, $script);
	my ($err, $out) = &run_script ($s, "$tmp/mustfail$n");
	die "The script did not make gnumeric fail\n" if $err == 0;
	die "Unexpected failure mode [$err]:\n$out\n"
	    unless ($err >> 8) == 1 && $out =~ $re;
    });
}

# -----------------------------------------------------------------------------

my @scripts = sort glob (&make_absolute ("$topsrc/test/gui") . "/*.script");
&GnumericTest::report_skip ("No scripts") unless @scripts;

foreach my $script (@scripts) {
    my ($name) = $script =~ m{([^/]+)\.script$};
    next if @only && !grep { $_ eq $name } @only;

    &check ($name, sub {
	my $dir = "$tmp/run-$name";
	my ($err, $out) = &run_script ($script, $dir);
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
	my $diff = `$ssdiff $ref $result 2>&1`;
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

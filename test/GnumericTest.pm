package GnumericTest;
use strict;
use Exporter;
use File::Basename qw(fileparse);
use Config;
use XML::Parser;
use IO::Select;
use POSIX ();
use Fcntl;
use File::Temp ();

$| = 1;

@GnumericTest::ISA = qw (Exporter);
@GnumericTest::EXPORT = qw(test_sheet_calc test_valgrind
                           test_importer test_exporter test_roundtrip
                           test_csv_format_guessing
			   test_ssindex sstest test_command message subtest
                           test_tool
                           setup_python_environment
                           make_absolute start_virtual_display
			   $ssconvert $sstest $ssdiff $ssgrep $gnumeric
                           $topsrc $top_builddir $q_distcheck
			   $subtests $samples corpus $PERL $PYTHON);
@GnumericTest::EXPORT_OK = qw(junkfile);

use vars qw($topsrc $top_builddir $q_distcheck $samples $default_subtests $default_corpus $PERL $PYTHON $verbose);
use vars qw($ssconvert $ssindex $sstest $ssdiff $ssgrep $gnumeric);
use vars qw($normalize_gnumeric);

$PYTHON = undef;

$PERL = $Config{'perlpath'};
$PERL .= $Config{'_exe'} if $^O ne 'VMS' && $PERL !~ m/$Config{'_exe'}$/i;

if ($0 eq '-e') {
    # Running as "perl -e '...'", so no idea about where we are
    $topsrc = '.';
} else {
    $topsrc = $0;
    $topsrc =~ s|/[^/]+$|/..|;
    $topsrc =~ s|/test/\.\.$||;
    $topsrc =~ s|^\./(.)|$1|g;
}

if (-d "../test") {
    $top_builddir = "..";
    # Probably correct
} elsif (-d "./test") {
    $top_builddir = ".";
} else {
    die "$0: Cannot determine top_builddir\n";
}

$samples = "$topsrc/samples"; $samples =~ s{^\./+}{};
$q_distcheck = (&make_absolute ($top_builddir) =~ m{/_build/});
$ssconvert = "$top_builddir/src/ssconvert";
$ssindex = "$top_builddir/src/ssindex";
$sstest = "$top_builddir/src/sstest";
$ssdiff = "$top_builddir/src/ssdiff";
$ssgrep = "$top_builddir/src/ssgrep";
$gnumeric = "$top_builddir/src/gnumeric";
$normalize_gnumeric = "$topsrc/test/normalize-gnumeric";
$verbose = 0;
$default_subtests = '*';
my $subtests = undef;
$default_corpus = 'full';
my $user_corpus = undef;

# -----------------------------------------------------------------------------

my @tempfiles;
END {
    unlink @tempfiles;
}

sub junkfile {
    my ($fn) = @_;
    push @tempfiles, $fn;
}

sub removejunk {
    my ($fn) = @_;
    unlink $fn;

    if (@tempfiles && $fn eq $tempfiles[-1]) {
	scalar (pop @tempfiles);
    }
}

sub invent_junkfile {
    my ($base) = @_;

    die "$0: problem with invent_junkfile $base\n" if $base =~ m{/};
    die "$0: problem with invent_junkfile $base\n" if $base !~ /^[^.]+\.[^.]+$/;

    my $me = $0;
    $me =~ s{^.*/}{};
    $me =~ s{\.pl$}{};
    $me =~ s/^(t\d+)-.*/$1/ or
	die "$0: problem with invent_junkfile $base $0\n";

    my $res = $base;
    $res =~ s/\./-$me./;

    $res =~ s{^(|.*/)(.*)$}{$1tmp-$2};

    if (-e $res) {
	die "$0: failed to remove $res: $!\n" unless unlink $res;
    }

    &junkfile ($res);

    return $res;
}

# -----------------------------------------------------------------------------

sub system_failure {
    my ($program,$code) = @_;

    if ($code == -1) {
	die "failed to run $program: $!\n";
    } elsif ($code & 127) {
	my $sig = $code & 127;
	die "$program died due to signal $sig\n";
    } else {
	my $ec = $code >> 8;
	die "$program exited with exit code $ec\n";
    }
}

sub read_file {
    my ($fn) = @_;

    open (my $f, '<', $fn) or die "Cannot open $fn: $!\n";
    local $/ = undef;
    my $lines = <$f>;
    close $f;

    return $lines;
}

sub write_file {
    my ($fn,$contents) = @_;

    open (my $f, '>', "$fn.tmp") or die "Cannot create $fn.tmp: $!\n";
    print $f $contents or die "Cannot write $fn.tmp: $!\n";
    close $f or die "Cannot close $fn.tmp: $!\n";
    rename "$fn.tmp", $fn or die "Cannot close $fn.tmp: $!\n"
}

sub update_file {
    my ($fn,$contents) = @_;

    my @stat = stat $fn;
    die "Cannot stat $fn: $!\n" unless @stat > 2;

    &write_file ($fn,$contents);

    chmod $stat[2], $fn or
	die "Cannot chmod $fn: $!\n";
}

# Print a string with each line prefixed by "| ".
sub dump_indented {
    my ($txt) = @_;
    return if $txt eq '';
    $txt =~ s/^/| /gm;
    $txt = "$txt\n" unless substr($txt, -1) eq "\n";
    print STDERR $txt;
}

sub find_program {
    my ($p, $nofail) = @_;

    if ($p =~ m{/}) {
	return $p if -x $p;
    } else {
	my $PATH = exists $ENV{'PATH'} ? $ENV{'PATH'} : '';
	foreach my $dir (split (':', $PATH)) {
	    $dir = '.' if $dir eq '';
	    my $tentative = "$dir/$p";
	    return $tentative if -x $tentative;
	}
    }

    return undef if $nofail;

    &report_skip ("$p is missing");
}

# -----------------------------------------------------------------------------

sub message {
    my ($message) = @_;
    print "-" x 79, "\n";
    my $me = $0;
    $me =~ s|^.*/||;
    foreach (split (/\n/, $message)) {
	print "$me: $_\n";
    }
}

# -----------------------------------------------------------------------------

sub subtest {
    my ($q) = @_;

    my $res = 0;
    foreach my $t (split (',', $subtests || $default_subtests)) {
	if ($t eq '*' || $t eq $q) {
	    $res = 1;
	    next;
	} elsif ($t eq '-*' || $t eq "-$q") {
	    $res = 0;
	    next;
	}
    }
    return $res;
}

# -----------------------------------------------------------------------------

my @dist_corpus =
    ("$samples/regress.gnumeric",
     "$samples/excel/address.xls",
     "$samples/excel/bitwise.xls",
     "$samples/excel/datefuns.xls",
     "$samples/excel/dbfuns.xls",
     "$samples/excel/engfuns.xls",
     "$samples/excel/finfuns.xls",
     "$samples/excel/functions.xls",
     "$samples/excel/infofuns.xls",
     "$samples/excel/logfuns.xls",
     "$samples/excel/lookfuns2.xls",
     "$samples/excel/lookfuns.xls",
     "$samples/excel/mathfuns.xls",
     "$samples/excel/objs.xls",
     "$samples/excel/operator.xls",
     "$samples/excel/sort.xls",
     "$samples/excel/statfuns.xls",
     "$samples/excel/textfuns.xls",
     "$samples/excel/yalta2008.xls",
     "$samples/excel12/cellstyle.xlsx",
     "$samples/excel12/database.xlsx",
     "$samples/excel12/ifs-funcs.xlsx",
     "$samples/excel12/countif.xlsx",
     "$samples/crlibm.gnumeric",
     "$samples/amath.gnumeric",
     "$samples/gamma.gnumeric",
     "$samples/linest.xls",
     "$samples/vba-725220.xls",
     "$samples/sumif.xls",
     "$samples/array-intersection.xls",
     "$samples/arrays.xls",
     "$samples/docs-samples.gnumeric",
     "$samples/ftest.xls",
     "$samples/ttest.xls",
     "$samples/chitest.xls",
     "$samples/vdb.gnumeric",
     "$samples/cronbach.gnumeric",
     "$samples/ilog.gnumeric",
     "$samples/numbermatch.gnumeric",
     "$samples/numtheory.gnumeric",
     "$samples/solver/afiro.mps",
     "$samples/solver/blend.mps",
     "$samples/auto-filter-tests.gnumeric",
     "$samples/cell-comment-tests.gnumeric",
     "$samples/colrow-tests.gnumeric",
     "$samples/cond-format-tests.gnumeric",
     "$samples/format-tests.gnumeric",
     "$samples/formula-tests.gnumeric",
     "$samples/graph-tests.gnumeric",
     "$samples/hlink-tests.gnumeric",
     "$samples/intersection-tests.gnumeric",
     "$samples/merge-tests.gnumeric",
     "$samples/names-tests.gnumeric",
     "$samples/number-tests.gnumeric",
     "$samples/object-tests.gnumeric",
     "$samples/page-setup-tests.gnumeric",
     "$samples/rich-text-tests.gnumeric",
     "$samples/sheet-formatting-tests.gnumeric",
     "$samples/sheet-names-tests.gnumeric",
     "$samples/sheet-tab-tests.gnumeric",
     "$samples/solver-tests.gnumeric",
     "$samples/split-panes-tests.gnumeric",
     "$samples/string-tests.gnumeric",
     "$samples/merge-tests.gnumeric",
     "$samples/selection-tests.gnumeric",
     "$samples/style-tests.gnumeric",
     "$samples/validation-tests.gnumeric",
     "$samples/recalc725.gnumeric",
    );

my @full_corpus =
    ("$samples/excel/chart-tests-excel.xls",   # Too big
     @dist_corpus);


sub corpus {
    my ($c) = @_;

    my $corpus = ($c // $user_corpus // $default_corpus);
    if ($corpus eq 'full') {
	return @full_corpus;
    } elsif ($corpus eq 'dist') {
	return @dist_corpus;
    } elsif ($corpus =~ /^random:(\d+)$/) {
	my $n = $1;
	my @corpus = grep { -r $_; } @full_corpus;
	while ($n < @corpus) {
	    my $i = int (rand() * @corpus);
	    splice @corpus, $i, 1;
	}
	return @corpus;
    } elsif ($corpus =~ m{^/(.*)/$}) {
	my $rx = $1;
	my @corpus = grep { /$rx/ } @full_corpus;
	return @corpus;
    } else {
	die "Invalid corpus specification\n";
    }
}

# -----------------------------------------------------------------------------

sub test_command {
    my ($cmd,$test) = @_;

    print STDERR "# $cmd\n" if $verbose;
    my $output = `$cmd 2>&1`;
    my $err = $?;
    &dump_indented ($output);
    die "Failed command: $cmd\n" if $err;

    local $_ = $output;
    if (&$test ($output)) {
	print STDERR "Pass\n";
    } else {
	die "Fail\n";
    }
}

# -----------------------------------------------------------------------------

sub sstest {
    my $test = shift @_;
    my $expected = shift @_;

    my @test = ref $test ? @$test : ($test);
    my $cmd = &quotearg ($sstest, @test);
    print STDERR "# $cmd\n" if $verbose;
    my $actual = `$cmd 2>&1`;
    my $err = $?;
    die "Failed command: $cmd\n" if $err;

    my $ok;
    if (ref $expected) {
	local $_ = $actual;
	$ok = &$expected ($_);
	if (!$ok) {
	    foreach (split ("\n", $actual)) {
		print "| $_\n";
	    }
	}
    } else {
	my @actual = split ("\n", $actual);
	chomp @actual;
	while (@actual > 0 && $actual[-1] eq '') {
	    my $dummy = pop @actual;
	}

	my @expected = split ("\n", $expected);
	chomp @expected;
	while (@expected > 0 && $expected[-1] eq '') {
	    my $dummy = pop @expected;
	}

	my $i = 0;
	while ($i < @actual && $i < @expected) {
	    last if $actual[$i] ne $expected[$i];
	    $i++;
	}
	if ($i < @actual || $i < @expected) {
	    $ok = 0;
	    print STDERR "Differences between actual and expected on line ", ($i + 1), ":\n";
	    print STDERR "Actual  : ", ($i < @actual ? $actual[$i] : "-"), "\n";
	    print STDERR "Expected: ", ($i < @expected ? $expected[$i] : "-"), "\n";
	} else {
	    $ok = 1;
	}
    }

    if ($ok) {
	print STDERR "Pass\n";
    } else {
	die "Fail.\n\n";
    }
}

# -----------------------------------------------------------------------------

sub test_sheet_calc {
    my $file = shift @_;
    my $pargs = (ref $_[0]) ? shift @_ : [];
    my ($range,$expected) = @_;

    &report_skip ("file $file does not exist") unless -r $file;

    my $tmp = fileparse ($file);
    $tmp =~ s/\.[a-zA-Z0-9]+$/.csv/;
    $tmp = &invent_junkfile ($tmp);

    my $cmd = "$ssconvert " . &quotearg (@$pargs, '--recalc', "--export-range=$range", $file, $tmp);
    if (0) {
	&test_valgrind ($cmd, 1, 1);
    } else {
	print STDERR "# $cmd\n" if $verbose;
	my $code = system ("$cmd 2>&1 | sed -e 's/^/| /' ");
	&system_failure ($ssconvert, $code) if $code;
    }

    my $actual = &read_file ($tmp);

    my $ok;
    if (ref $expected) {
	local $_ = $actual;
	$ok = &$expected ($_);
    } else {
	$ok = ($actual eq $expected);
    }

    &removejunk ($tmp);

    if ($ok) {
	print STDERR "Pass\n";
    } else {
	$actual =~ s/\s+$//;
	&dump_indented ($actual);
	die "Fail.\n\n";
    }
}

# -----------------------------------------------------------------------------

my $import_db = 'import-db';

# Modes:
#   check: check that conversion produces right file
#   create-db: save the current corresponding .gnumeric
#   diff: diff conversion against saved .gnumeric
#   update-SHA-1: update $0 to show current SHA-1  [validate first!]

sub test_importer {
    my ($file,$sha1,$args) = @_;

    my $mode = $args->{'mode'};

    my $tmp = fileparse ($file);
    ($tmp =~ s/\.[a-zA-Z0-9]+$/.gnumeric/ ) or ($tmp .= '.gnumeric');
    if ($mode eq 'create-db') {
	-d $import_db or mkdir ($import_db, 0777) or
	    die "Cannot create $import_db: $!\n";
	$tmp = "$import_db/$tmp";
    } elsif ($mode eq 'diff') {
	# Nothing
    } else {
	$tmp = &invent_junkfile ($tmp);
    }

    &report_skip ("file $file does not exist") unless -r $file;

    my $code = system ("$ssconvert '$file' '$tmp' 2>&1 | sed -e 's/^/| /'");
    &system_failure ($ssconvert, $code) if $code;

    my @normalize = ($PERL, $normalize_gnumeric);
    push @normalize, '--ignore-default-size' if $args->{'nofont'};
    my $norm = &quotearg (@normalize);

    my $htxt = `zcat -f '$tmp' | $norm | sha1sum`;
    my $newsha1 = lc substr ($htxt, 0, 40);
    die "SHA-1 failure\n" unless $newsha1 =~ /^[0-9a-f]{40}$/;

    if ($mode eq 'check') {
	if ($sha1 ne $newsha1) {
	    die "New SHA-1 is $newsha1; expected was $sha1\n";
	}
	print STDERR "Pass\n";
    } elsif ($mode eq 'create-db') {
	if ($sha1 ne $newsha1) {
	    warn ("New SHA-1 is $newsha1; expected was $sha1\n");
	}
	# No file to remove
	return;
    } elsif ($mode eq 'diff') {
	my $saved = "$import_db/$tmp";
	die "$saved not found\n" unless -r $saved;

	my $tmp1 = "$tmp-old";
	&junkfile ($tmp1);
	my $code1 = system ("zcat -f '$saved' >'$tmp1'");
	&system_failure ('zcat', $code1) if $code1;

	my $tmp2 = "$tmp-new";
	&junkfile ($tmp2);
	my $code2 = system ("zcat -f '$tmp' >'$tmp2'");
	&system_failure ('zcat', $code2) if $code2;

	my $code3 = system ('diff', @ARGV, $tmp1, $tmp2);

	&removejunk ($tmp2);
	&removejunk ($tmp1);
    } elsif ($mode =~ /^update-(sha|SHA)-?1/) {
	if ($sha1 ne $newsha1) {
	    my $script = &read_file ($0);
	    my $count = ($script =~ s/\b$sha1\b/$newsha1/g);
	    die "SHA-1 found in script $count times\n" unless $count == 1;
	    &update_file ($0, $script);
	}
	return;
    } else {
	die "Invalid mode \"$mode\"\n";
    }

    &removejunk ($tmp);
}

# -----------------------------------------------------------------------------

sub test_exporter {
    my ($file,$ext) = @_;

    &report_skip ("file $file does not exist") unless -r $file;

    my $tmp = fileparse ($file);
    $tmp =~ s/\.([a-zA-Z0-9]+)$//;
    $ext = $1 unless defined $ext;
    $ext or die "Must have extension for export test.";
    my $code;
    my $keep = 0;

    my $tmp1 = "$tmp.gnumeric";
    $tmp1 = &invent_junkfile ($tmp1) unless $keep;
    {
	my $cmd = &quotearg ($ssconvert, $file, $tmp1);
	print STDERR "# $cmd\n" if $verbose;
	my $code = system ("$cmd 2>&1 | sed -e 's/^/| /'");
	&system_failure ($ssconvert, $code) if $code;
    }

    my $tmp2 = "$tmp-new.$ext";
    $tmp2 = &invent_junkfile ($tmp2) unless $keep;
    {
	my $cmd = &quotearg ($ssconvert, $file, $tmp2);
	print STDERR "# $cmd\n" if $verbose;
	my $code = system ("$cmd 2>&1 | sed -e 's/^/| /'");
	&system_failure ($ssconvert, $code) if $code;
    }

    my $tmp3 = "$tmp-new.gnumeric";
    $tmp3 = &invent_junkfile ($tmp3) unless $keep;
    {
	my $cmd = &quotearg ($ssconvert, $tmp2, $tmp3);
	print STDERR "# $cmd\n" if $verbose;
	my $code = system ("$cmd 2>&1 | sed -e 's/^/| /'");
	&system_failure ($ssconvert, $code) if $code;
    }

    my $tmp4 = "$tmp.xml";
    $tmp4 = &invent_junkfile ($tmp4) unless $keep;
    $code = system (&quotearg ("zcat", "-f", $tmp1) . "| $PERL $normalize_gnumeric >" . &quotearg ($tmp4));
    &system_failure ('zcat', $code) if $code;

    my $tmp5 = "$tmp-new.xml";
    $tmp5 = &invent_junkfile ($tmp5) unless $keep;
    &junkfile ($tmp5) unless $keep;
    $code = system (&quotearg ("zcat" , "-f", $tmp3) . " | $PERL $normalize_gnumeric >" . &quotearg ($tmp5));
    &system_failure ('zcat', $code) if $code;

    $code = system ('diff', '-u', $tmp4, $tmp5);
    &system_failure ('diff', $code) if $code;

    print STDERR "Pass\n";
}

# -----------------------------------------------------------------------------

sub test_csv_format_guessing {
    my (%args) = @_;
    my $data = $args{'data'};

    my $keep = 0;

    my $datafn = "test-data.csv";
    $datafn = &invent_junkfile ($datafn) unless $keep;
    &write_file ($datafn, $data);

    my $outfn = "test-data.gnumeric";
    $outfn = &invent_junkfile ($outfn) unless $keep;

    local $ENV{'GNM_DEBUG'} = 'stf';
    my $cmd = &quotearg ($ssconvert, $datafn, $outfn);
    print STDERR "# $cmd\n" if $verbose;
    my $out = `$cmd 2>&1`;

    if ($out !~ m/^\s*fmt\.0\s*=\s*(\S+)\s*$/m) {
	die "Failed to guess any format\n";
    }
    my $guessed = $1;

    my $ok;
    {
	local $_ = $guessed;
	$ok = &{$args{'format'}} ($_);
    }

    if ($verbose || !$ok) {
	print STDERR "Data:\n";
	foreach (split ("\n", $data)) {
	    print STDERR "| $_\n";
	}
	print STDERR "Result:\n";
	foreach (split ("\n", $out)) {
	    print STDERR "| $_\n";
	}
    }

    die "Guessed wrong format: $guessed\n" unless $ok;

    if (exists $args{'decimal'}) {
	if ($out !~ m/^\s*fmt\.0\.dec\s*=\s*(\S+)\s*$/m) {
	    die "Failed to guess any decimal separator\n";
	}
	my $guessed = $1;
	my $ok = ($1 eq $args{'decimal'});

	die "Guessed wrong decimal separator: $guessed\n" unless $ok;
    }

    if (exists $args{'thousand'}) {
	if ($out !~ m/^\s*fmt\.0\.thou\s*=\s*(\S+)\s*$/m) {
	    die "Failed to guess any thousands separator\n";
	}
	my $guessed = $1;
	my $ok = ($1 eq $args{'thousand'});

	die "Guessed wrong thousands separator: $guessed\n" unless $ok;
    }

    &removejunk ($outfn) unless $keep;
    &removejunk ($datafn) unless $keep;
}

# -----------------------------------------------------------------------------

# The BIFF formats leave us with a msole:codepage property
my $drop_codepage_filter =
    "$PERL -p -e '\$_ = \"\" if m{<meta:user-defined meta:name=.msole:codepage.}'";

my $drop_generator_filter =
    "$PERL -p -e '\$_ = \"\" if m{<meta:generator>}'";

# BIFF7 doesn't store cell comment author
my $no_author_filter = "$PERL -p -e 's{ Author=\"[^\"]*\"}{};'";

# BIFF7 cannot store rich text comments
my $no_rich_comment_filter = "$PERL -p -e 'if (/gnm:CellComment/) { s{ TextFormat=\"[^\"]*\"}{}; }'";

# Excel cannot have superscript and subscript at the same time
my $supersub_filter = "$PERL -p -e 's{\\[superscript=1:(\\d+):(\\d+)\\]\\[subscript=1:(\\d+):\\2\\]}{[superscript=1:\$1:\$3][subscript=1:\$3:\$2]};'";

my $noframe_filter = "$PERL -p -e '\$_ = \"\" if m{<gnm:SheetWidgetFrame .*/>}'";

my $noasindex_filter = "$PERL -p -e 'if (/gnm:SheetWidget(List|Combo)/) { s{( OutputAsIndex=)\"\\d+\"}{\$1\"0\"}; }'";

my $ods_strict_filter =
    "$PERL -p -e 's/(placement=\")\\w+(\")/\$1XXX\$2/ if m{<gnm:comments}'";

sub normalize_filter {
    my ($f) = @_;
    return 'cat' unless defined $f;

    $f =~ s/\bstd:drop_codepage\b/$drop_codepage_filter/;
    $f =~ s/\bstd:drop_generator\b/$drop_generator_filter/;
    $f =~ s/\bstd:no_author\b/$no_author_filter/;
    $f =~ s/\bstd:no_rich_comment\b/$no_rich_comment_filter/;
    $f =~ s/\bstd:supersub\b/$supersub_filter/;
    $f =~ s/\bstd:noframewidget\b/$noframe_filter/;
    $f =~ s/\bstd:nocomboasindex\b/$noasindex_filter/;
    $f =~ s/\bstd:ods_strict\b/$ods_strict_filter/;

    return $f;
}

# -----------------------------------------------------------------------------

sub test_roundtrip {
    my ($file,%named_args) = @_;

    &report_skip ("file $file does not exist") unless -r $file;

    my $format = $named_args{'format'};
    my $newext = $named_args{'ext'};
    my $resize = $named_args{'resize'};
    my $ignore_failure = $named_args{'ignore_failure'};

    my $filter0 = &normalize_filter ($named_args{'filter0'});
    my $filter1 = &normalize_filter ($named_args{'filter1'} ||
 				     $named_args{'filter'});
    my $filter2 = &normalize_filter ($named_args{'filter2'} ||
				     $named_args{'filter'});

    my $tmp = fileparse ($file);
    $tmp =~ s/\.([a-zA-Z0-9]+)$// or die "Must have extension for roundtrip test.";
    my $ext = $1;
    my $code;

    my $file_resized = $file;
    if ($resize) {
	$file_resized =~ s{^.*/}{};
	$file_resized =~ s/(\.gnumeric)$/-resize$1/;
	$file_resized = &invent_junkfile ($file_resized);
	my $cmd = &quotearg ($ssconvert, "--resize", $resize, $file, $file_resized);
	print STDERR "# $cmd\n" if $verbose;
	$code = system ("$cmd 2>&1 | sed -e 's/^/| /'");
	&system_failure ($ssconvert, $code) if $code;
	die "Failed to produce $file_resized\n" unless -r $file_resized;
    }

    my $file_filtered = $file_resized;
    if ($filter0) {
	$file_filtered =~ s{^.*/}{};
	$file_filtered =~ s/(\.gnumeric)$/-filter$1/;
	$file_filtered = &invent_junkfile ($file_filtered);
	my $cmd = "zcat " . &quotearg ($file_resized) . " | $filter0 >" . &quotearg ($file_filtered);
	print STDERR "# $cmd\n" if $verbose;
	$code = system ("($cmd) 2>&1 | sed -e 's/^/| /'");
	&system_failure ($ssconvert, $code) if $code;
	die "Failed to produce $file_filtered\n" unless -r $file_filtered;
    }

    my $tmp1 = &invent_junkfile ("$tmp.$newext");
    {
	my $cmd = &quotearg ($ssconvert, "-T", $format, $file_filtered, $tmp1);
	print STDERR "# $cmd\n" if $verbose;
	my $code = system ("$cmd 2>&1 | sed -e 's/^/| /'");
	&system_failure ($ssconvert, $code) if $code;
	die "Failed to produce $tmp1\n" unless -r $tmp1;
    }

    my $tmp2 = &invent_junkfile ("$tmp-new.$ext");
    {
	my $cmd = &quotearg ($ssconvert, $tmp1, $tmp2);
	print STDERR "# $cmd\n" if $verbose;
	my $code = system ("$cmd 2>&1 | sed -e 's/^/| /'");
	&system_failure ($ssconvert, $code) if $code;
	die "Failed to produce $tmp2\n" unless -r $tmp2;
    }

    my $tmp_xml = &invent_junkfile ("$tmp.xml");
    {
	my $cmd1 = &quotearg ('zcat', '-f', $file_filtered);
	my $cmd = "$cmd1 | $PERL $normalize_gnumeric | $filter1 >" . &quotearg ($tmp_xml);
	print STDERR "# $cmd\n" if $verbose;
	$code = system ("$cmd");
	&system_failure ('zcat', $code) if $code;
    }

    my $tmp2_xml = &invent_junkfile ("$tmp-new.xml");
    {
	my $cmd1 = &quotearg ('zcat', '-f', $tmp2);
	my $cmd = "$cmd1 | $PERL $normalize_gnumeric | $filter2 >" . &quotearg ($tmp2_xml);
	print STDERR "# $cmd\n" if $verbose;
	$code = system ("$cmd");
	&system_failure ('zcat', $code) if $code;
    }

    $code = system ('diff', '-u', $tmp_xml, $tmp2_xml);
    if ($code && !$ignore_failure) {
	if ($code == 256) {
	    die "Fail\n";
	} else {
	    &system_failure ('diff', $code);
	}
    }

    print STDERR "Pass\n";
}

# -----------------------------------------------------------------------------

sub test_valgrind {
    my ($cmd,$uselibtool,$qreturn) = @_;

    local (%ENV) = %ENV;
    $ENV{'G_DEBUG'} .= ':gc-friendly:resident-modules';
    $ENV{'G_SLICE'} = 'always-malloc';

    # Turn off python's crazy malloc that likes to read memory it does
    # not own.  That will trigger valgrind complaints (or spurious
    # breakpoints in gdb, for example).
    $ENV{'PYTHONMALLOC'} = 'malloc';

    # Turn off avx versions of libc functions.  Those have a bad habit
    # of reading beyond the end of the string in a way that tickles
    # valgrind
    $ENV{'GLIBC_TUNABLES'} = 'glibc.cpu.hwcaps=-AVX2,-AVX';

    delete $ENV{'VALGRIND_OPTS'};

    my $outfile = &invent_junkfile ('valgrind.log');

    my $valhelp = `valgrind --help 2>&1`;
    &report_skip ("Valgrind is not available") unless defined $valhelp;
    die "Problem running valgrind.\n" unless $valhelp =~ /log-file/;

    my $valvers = `valgrind --version`;
    die "Problem running valgrind.\n"
	unless $valvers =~ /^valgrind-(\d+)\.(\d+)\.(\d+)/;
    $valvers = $1 * 10000 + $2 * 100 + $3;
    &report_skip ("Valgrind is too old") unless $valvers >= 30500;

    $cmd = "--gen-suppressions=all $cmd";

    {
	my $suppfile = &make_absolute ("$topsrc/test/common.supp");
	&report_skip ("file $suppfile does not exist") unless -r $suppfile;
	$cmd = "--suppressions=$suppfile $cmd" if -r $suppfile;
    }

    {
	my $suppfile = &make_absolute ("$topsrc/test/gui.supp");
	$cmd = "--suppressions=$suppfile $cmd" if -r $suppfile;
    }

    {
	my $suppfile = &make_absolute ($0);
	$suppfile =~ s/\.pl$/.supp/;
	$cmd = "--suppressions=$suppfile $cmd" if -r $suppfile;
    }

    # $cmd = "--show-reachable=yes $cmd";
    $cmd = "--show-below-main=yes $cmd";
    # Due to lack of debug symbols suppressions don't work well
    $cmd = "--leak-check=" . ($q_distcheck ? "no" : "full") . " $cmd";
    $cmd = "--num-callers=20 $cmd";
    $cmd = "--track-fds=yes $cmd";
    $cmd = "--enable-debuginfod=yes $cmd";

    if ($valhelp =~ /--log-file-exactly=/) {
	$cmd = "--log-file-exactly=$outfile $cmd";
    } else {
	$cmd = "--log-file=$outfile $cmd";
    }
    $cmd = "valgrind $cmd";
    $cmd = &make_absolute ("$top_builddir/libtool")
	. " --mode=execute $cmd" if $uselibtool;

    print STDERR "# $cmd\n" if $verbose;
    my $code = system ($cmd);
    &system_failure ('valgrind', $code) if $code;

    my $txt = &read_file ($outfile);
    &removejunk ($outfile);
    my $errors = ($txt =~ /ERROR\s+SUMMARY:\s*(\d+)\s+errors?/i)
	? $1
	: -1;
    if ($errors == 0) {
	# &dump_indented ($txt);
	print STDERR "Pass\n" unless $qreturn;
	return 0;
    }

    &dump_indented ($txt);
    die "Fail\n" unless $qreturn;
    return 1;
}

# -----------------------------------------------------------------------------

sub test_ssindex {
    my ($file,$test) = @_;

    &report_skip ("file $file does not exist") unless -r $file;

    my $xmlfile = fileparse ($file);
    $xmlfile =~ s/\.[a-zA-Z0-9]+$/.xml/;
    $xmlfile = &invent_junkfile ($xmlfile);

    {
	my $cmd = &quotearg ($ssindex, "--index", $file);
	print STDERR "# $cmd\n" if $verbose;
	my $output = `$cmd 2>&1 >'$xmlfile'`;
	my $err = $?;
	&dump_indented ($output);
	die "Failed command: $cmd\n" if $err;
    }

    my $parser = new XML::Parser ('Style' => 'Tree');
    my $tree = $parser->parsefile ($xmlfile);
    &removejunk ($xmlfile);

    my @items;

    die "$0: Invalid parse tree from ssindex.\n"
	unless (ref ($tree) eq 'ARRAY' && $tree->[0] eq "gnumeric");
    my @children = @{$tree->[1]};
    my $attrs = shift @children;

    while (@children) {
	my $tag = shift @children;
	my $content = shift @children;

	if ($tag eq '0') {
	    # A text node
	    goto FAIL unless $content =~ /^\s*$/;
	} elsif ($tag eq 'data') {
	    my @dchildren = @$content;
	    my $dattrs = shift @dchildren;
	    die "$0: Unexpected attributes in data tag\n" if keys %$dattrs;
	    die "$0: Unexpected data tag content.\n" if @dchildren != 2;
	    die "$0: Unexpected data tag content.\n" if $dchildren[0] ne '0';
	    my $data = $dchildren[1];
	    push @items, $data;
	} else {
	    die "$0: Unexpected tag \"$tag\".\n";
	}
    }

    local $_ = \@items;
    if (&$test ($_)) {
	print STDERR "Pass\n";
    } else {
      FAIL:
	die "Fail\n";
    }
}

# -----------------------------------------------------------------------------

sub test_tool {
    my $ptest_opts = ref $_[0] ? shift @_ : {};
    my ($file,$tool,$tool_args,$range,$test) = @_;

    &report_skip ("file $file does not exist") unless -r $file;

    my @args;
    push @args, "--export-range=$range" if defined $range;
    push @args, "--tool-test=$tool";
    for (my $i = 0; $i + 1 < @$tool_args; $i += 2) {
	my $k = $tool_args->[$i];
	my $v = $tool_args->[$i + 1];
	push @args, "--tool-test=$k:$v";
    }

    my $tmp = &invent_junkfile ("tool.csv");
    my $cmd = &quotearg ($ssconvert, @args, $file, $tmp);

    if ($ptest_opts->{'valgrind'}) {
	&test_valgrind ($cmd, 1);
    } else {
	print STDERR "# $cmd\n" if $GnumericTest::verbose;
	my $code = system ($cmd);
	&system_failure ($ssconvert, $code) if $code;
    }
    my $actual = &read_file ($tmp);

    &removejunk ($tmp);

    if (&$test ($actual)) {
	print STDERR "Pass\n";
    } else {
	&GnumericTest::dump_indented ($actual);
	die "Fail\n";
    }
}

# -----------------------------------------------------------------------------

sub has_linear_solver {
    return (defined (&find_program ('lp_solve', 1)) ||
	    defined (&find_program ('glpsol', 1)));
}

# -----------------------------------------------------------------------------

sub make_absolute {
    my ($fn) = @_;

    return $fn if $fn =~ m{^/};
    $fn =~ s{^\./+([^/])}{$1};
    my $pwd = $ENV{'PWD'};
    $pwd .= '/' unless $pwd =~ m{/$};
    return "$pwd$fn";
}

# -----------------------------------------------------------------------------

sub setup_python_environment {
    $PYTHON = `grep '^#define PYTHON_INTERPRETER ' $top_builddir/gnumeric-config.h 2>&1`;
    chomp $PYTHON;
    $PYTHON =~ s/^[^"]*"(.*)"\s*$/$1/;
    &report_skip ("Missing python interpreter") unless -x $PYTHON;

    # Make sure we load introspection preferentially from build directory
    my $v = 'GI_TYPELIB_PATH';
    my $dir = "$top_builddir/src";
    $ENV{$v} = ($ENV{$v} || '') eq '' ? $dir : $dir . ':' . $ENV{$v};

    # Ditto for shared libraries
    $v = 'LD_LIBRARY_PATH';
    $dir = "$top_builddir/src/.libs";
    $ENV{$v} = ($ENV{$v} || '') eq '' ? $dir : $dir . ':' . $ENV{$v};

    $ENV{'GNM_TEST_INTROSPECTION_DIR'} = &make_absolute ("$topsrc/introspection/gi/overrides");

    # Don't litter
    $ENV{'PYTHONDONTWRITEBYTECODE'} = 1;

    $0 = &make_absolute ($0);
    $ENV{'GNM_TEST_TOP_BUILDDIR'} = $top_builddir;
}

# -----------------------------------------------------------------------------

sub quotearg {
    return join (' ', map { &quotearg1 ($_) } @_);
}

sub quotearg1 {
    my ($arg) = @_;

    return "''" if $arg eq '';
    my $res = '';
    while ($arg ne '') {
	if ($arg =~ m!^([-=/._a-zA-Z0-9:]+)!) {
	    $res .= $1;
	    $arg = substr ($arg, length $1);
	} else {
	    $res .= "\\" . substr ($arg, 0, 1);
	    $arg = substr ($arg, 1);
	}
    }
    return $res;
}

# -----------------------------------------------------------------------------

sub report_skip {
    my ($txt) = @_;

    print "SKIP -- $txt\n";
    # 77 is magic for automake
    exit 77;
}

# -----------------------------------------------------------------------------
# Virtual displays, for the tests that need real GTK widgets.
#
# start_virtual_display() starts the first of Xvfb and Xephyr that works, and
# points the environment at it so that child processes use it.  Its optional
# argument names a backend, in which case only that one is tried.  It skips
# the whole test (exit 77) when no server can be started.  Xephyr is nested,
# so it needs the DISPLAY of a parent server.  The server is stopped, and its
# files removed, when the script ends.

my $vd_owner = 0;			# pid that started the server
my $vd_pid = 0;				# the server, 0 when not running
my $vd_log = 'virtual-x-server.log';	# its output

END {
    # Keep the exit status; waitpid() would clobber $? and mask a
    # valgrind induced die.
    local $?;
    if ($vd_owner == $$) {
	&_vd_stop ();
	unlink $vd_log;
    }
}

sub _vd_stop {
    return unless $vd_pid;
    kill 'TERM', $vd_pid;
    waitpid ($vd_pid, 0);
    $vd_pid = 0;
}

# True if the server has exited (and has been reaped).
sub _vd_exited {
    return 1 unless $vd_pid;
    my $r = waitpid ($vd_pid, POSIX::WNOHANG ());
    return 0 unless $r == $vd_pid || $r == -1;
    $vd_pid = 0;
    return 1;
}

sub _vd_log_text {
    return -r $vd_log ? &read_file ($vd_log) : '';
}

# Run a server with its output going to the log file.  CHILD_SETUP, if
# given, runs in the child just before exec.  Returns the pid.
sub _vd_spawn {
    my ($child_setup, @cmd) = @_;

    open (my $log, '>', $vd_log) or die "Cannot create $vd_log: $!\n";
    $vd_owner = $$;
    my $pid = fork ();
    die "Cannot fork: $!\n" unless defined $pid;
    if ($pid == 0) {
	open (STDOUT, '>&', $log);
	open (STDERR, '>&', $log);
	&$child_setup () if $child_setup;
	{
	    no warnings 'exec';
	    exec { $cmd[0] } @cmd;
	}
	# _exit, so that the child does not run our END block.
	POSIX::_exit (127);
    }
    close $log;
    return $pid;
}

# Each starter returns (\%env, $description) on success, where %env gives
# the environment to use (an undefined value means "unset it"), and
# (undef, $error, $server_log) on failure.

# Start an X server that reports its display number on a pipe.
sub _vd_x_server {
    my ($name, $program, @args) = @_;

    # The server needs a place to put its unix socket.
    mkdir '/tmp/.X11-unix' unless -d '/tmp/.X11-unix';

    # Let the server pick a free display and report the number back to us
    # when it is ready to accept connections.
    my ($rfd, $wfd);
    pipe ($rfd, $wfd) or die "Cannot create a pipe: $!\n";
    fcntl ($wfd, F_SETFD, 0) or die "Cannot clear close-on-exec: $!\n";

    $vd_pid = &_vd_spawn (sub { close $rfd },
			  $program, '-displayfd', fileno ($wfd), @args);
    close $wfd;

    my $display;
    {
	my $sel = IO::Select->new ($rfd);
	my $buf = '';
	my $deadline = time () + 20;

	# Some servers write the number and the terminating newline
	# separately.  Read until the newline (or EOF): closing our end
	# after the first piece would make the server's second write fail
	# with EPIPE, which is fatal to it.
	while ($buf !~ /\n/ && (my $left = $deadline - time ()) > 0) {
	    last unless $sel->can_read ($left);
	    my $n = sysread ($rfd, $buf, 16, length $buf);
	    last unless $n;
	}
	$display = $1 if $buf =~ /^(\d+)/;
    }
    close $rfd;

    if (!defined $display) {
	my $log = &_vd_log_text ();
	&_vd_stop ();
	return (undef, "$name failed to start", $log);
    }

    return ({ DISPLAY => ":$display",
	      WAYLAND_DISPLAY => undef,
	      GDK_BACKEND => 'x11' },
	    "$name on :$display");
}

sub _vd_xvfb {
    my $xvfb = &find_program ('Xvfb', 1);
    return (undef, 'Xvfb is not available', undef) unless defined $xvfb;

    # GLX is disabled: widget creation does not need it, and some drivers
    # crash the server while initializing it.
    #
    # Pin the resolution to 96 dpi: cell sizes convert pixels to points, so
    # saved files would otherwise depend on the server's default DPI.
    return &_vd_x_server ('Xvfb', $xvfb,
			  '-screen', '0', '1280x1024x24',
			  '-dpi', '96',
			  '-extension', 'GLX', '-nolisten', 'tcp');
}

sub _vd_xephyr {
    my $xephyr = &find_program ('Xephyr', 1);
    return (undef, 'Xephyr is not available', undef) unless defined $xephyr;

    # Xephyr is nested, so it needs the inherited DISPLAY of a parent server.
    return (undef, 'Xephyr needs a parent DISPLAY', undef)
	unless defined $ENV{'DISPLAY'} && $ENV{'DISPLAY'} ne '';

    # Resolution pinned as for Xvfb above.
    return &_vd_x_server ('Xephyr', $xephyr,
			  '-screen', '1280x1024x24',
			  '-dpi', '96',
			  '-extension', 'GLX', '-nolisten', 'tcp');
}

sub start_virtual_display {
    my ($backend) = @_;
    my (@errors, @logs);
    my @server;

    if (defined $backend) {
	my %known = (
	    'xvfb' => \&_vd_xvfb,
	    'xephyr' => \&_vd_xephyr,
	);
	die "Unknown virtual display backend \"$backend\"\n"
	    unless exists $known{$backend};
	@server = ($known{$backend});
    } else {
	@server = (\&_vd_xvfb, \&_vd_xephyr);
    }

    foreach my $start (@server) {
	my ($env, $what, $log) = &$start ();

	if ($env) {
	    foreach my $key (keys %$env) {
		if (defined $env->{$key}) {
		    $ENV{$key} = $env->{$key};
		} else {
		    delete $ENV{$key};
		}
	    }
	    # The canberra sound module forks for PulseAudio when a Gdk
	    # event sound plays, which confuses valgrind's per-process
	    # accounting.  Tests have no business making noise anyway.
	    delete $ENV{'GTK_MODULES'};

	    print "Virtual display: $what\n";
	    return $what;
	}

	push @errors, $what if defined $what;
	push @logs, $log if defined $log && $log ne '';
    }

    &dump_indented (join ('', @logs));
    &report_skip (@errors ? join ('; ', @errors)
		  : 'no virtual display is available');
}

# -----------------------------------------------------------------------------
# Setup a consistent environment

&report_skip ("all tests skipped") if exists $ENV{'GNUMERIC_SKIP_TESTS'};

delete $ENV{'G_SLICE'};
$ENV{'G_DEBUG'} = 'fatal_criticals';

delete $ENV{'LANG'};
delete $ENV{'LANGUAGE'};
foreach (keys %ENV) { delete $ENV{$_} if /^LC_/; }
$ENV{'LC_ALL'} = 'C';

# libgsf listens for this
delete $ENV{'WINDOWS_LANGUAGE'};

my $seed = time();

while (1) {
    if (@ARGV && $ARGV[0] eq '--verbose') {
	$verbose = 1;
	scalar shift @ARGV;
	next;
    } elsif (@ARGV > 1 && $ARGV[0] eq '--subtests') {
	scalar shift @ARGV;
	$subtests = shift @ARGV;
    } elsif (@ARGV > 1 && $ARGV[0] eq '--corpus') {
	scalar shift @ARGV;
	$user_corpus = shift @ARGV;
    } else {
	last;
    }
}

srand ($seed);

1;

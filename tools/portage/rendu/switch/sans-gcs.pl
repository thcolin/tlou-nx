#!/usr/bin/perl
# SPDX-License-Identifier: GPL-2.0-or-later
# sans-gcs.pl <elf> : retire de libgcc les deux instructions de la pile gardée (ARMv9.4). La Switch passe toujours à côté,
# mais Ryujinx traduit la fonction entière et s'arrête dessus à la première exception C++.
use strict;
local $/;
open(my $f, '+<:raw', $ARGV[0]) or die "$ARGV[0] : $!";
my $d = <$f>;
my %par = ("\x21\x25\x3b\xd5" => "\xe1\x03\x1f\xaa", "\x3f\x77\x2b\xd5" => "\x1f\x20\x03\xd5"); # mrs x1, gcspr_el0 -> mov x1, xzr ; gcspopm -> nop
my $n = 0;
while ($d =~ /\x21\x25\x3b\xd5|\x3f\x77\x2b\xd5/g) {
    my $p = pos($d) - 4;
    next if $p % 4;
    my $q = substr($d, $p, 4);
    substr($d, $p, 4) = $par{$q};
    pos($d) = $p + 4;
    $n++;
}
seek($f, 0, 0);
print $f $d;
close($f);
print "sans-gcs : $n instructions\n";

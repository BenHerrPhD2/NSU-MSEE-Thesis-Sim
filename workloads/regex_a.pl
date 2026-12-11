
my %h; my $n = 0;
open(my $f, "<", $ARGV[0]) or die;
while (my $l = <$f>) {
  for my $w (split /\s+/, $l) {
    if ($w =~ /^(th|qu)/) { $h{$1}++ } elsif ($w =~ /(ing|ed)$/) { $h{$1}++ } else { $n++ }
    $w =~ s/[aeiou]/X/g;
  }
}
print join(",", map {"$_=$h{$_}"} sort keys %h), " $n\n";

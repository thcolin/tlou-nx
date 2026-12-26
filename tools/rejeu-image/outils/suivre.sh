# suivre.sh <secondes> : attend la fin de l'émulateur
S=emulateur/sd; f=$(($(date +%s)+$1)); sleep 12
while [ $(date +%s) -lt $f ]; do grep -q "sortie" $S/journal.txt 2>/dev/null && break; sleep 2; done
grep "VARIANTE\|RÉS\|différ\|deko\|ERREUR\|arrêt\|ABAND\|absent\|tissu :" $S/journal.txt | cut -c1-230

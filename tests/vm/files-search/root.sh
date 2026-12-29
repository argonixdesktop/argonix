h=/home/tester; mkdir -p $h/Documents/Work/Invoices $h/Pictures/Holiday $h/Downloads $h/Desktop $h/Music $h/Movies "$h/Documents/Old invoices"
for i in January February March; do echo x > "$h/Documents/Work/Invoices/Invoice $i.pdf"; done
echo x > "$h/Documents/Invoice template.odt"; echo x > $h/Documents/notes.txt; echo x > "$h/Downloads/invoice-scan.png"; echo x > $h/Pictures/Holiday/beach.jpg; echo x > "$h/Documents/Résumé.pdf"; mkdir $h/.cache; echo x > $h/.cache/invoice-secret
cp "/argon/System/Library/Desktop Pictures/"*.jpg $h/Pictures/ ; chown -R tester:tester $h
while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 3

echo done
# what the clicks did, looked at at the end
sleep 13
check() { eval "$2" && echo "PASS: $1" || echo "FAIL: $1"; }
d=/home/tester/Documents
check "duplicate lies beside the original" '[ -d "$d/Old invoices copy" ] && [ ! -e "/home/tester/Old invoices copy" ]'
check "one result went to the Trash" '[ ! -e "$d/Invoice template.odt" ] && [ -n "$(find /home/tester -path "*rash*" -name "Invoice template.odt")" ]'
check "the rest is where it was" '[ $(ls "$d/Work/Invoices" | wc -l) = 3 ]'
check "Files still runs" 'pgrep -x Finder > /dev/null'

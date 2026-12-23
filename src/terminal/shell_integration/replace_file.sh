# Puts another text into a file, all of it or nothing. Prints "changed" and leaves
# the file alone when it does not have the text it had before.
set -e
file=$(readlink -f -- @file@) # A link stays one.
now=
if [ -e "$file" ]; then
    : >> "$file" # Fails for a file that is not to be written.
    now=$(base64 < "$file" | tr -d '\n')
fi
new=$(mktemp "$file.XXXXXX")
trap 'rm -f -- "$new"' EXIT
if [ -e "$file" ]; then cp -p -- "$file" "$new"; else chmod 644 "$new"; fi
base64 -d > "$new" <<'END'
@after@
END
if [ "$now" != '@before@' ]; then
    echo changed
    exit
fi
mv -f -- "$new" "$file"

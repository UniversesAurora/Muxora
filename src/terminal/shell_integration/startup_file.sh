# Prints the name of the file the user's shell reads when it starts, and then what
# is in it. For another shell than these, prints the name of the shell.
shell=$(getent passwd "$(id -u)" | cut -d: -f7)
case $shell in
*/bash) file=$HOME/.bashrc ;;
*/zsh) file=${ZDOTDIR:-$HOME}/.zshrc ;;
*) printf '%s\n' "$shell"; exit ;;
esac
printf '%s\n' "$file"
if [ -e "$file" ]; then cat "$file"; fi

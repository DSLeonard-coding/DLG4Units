branch="${1:-master}"
wget -qO- https://raw.githubusercontent.com/DSLeonard-coding/CSP/master/install.sh | CSP_REF=${branch} sh

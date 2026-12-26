module "Diagnostics" api="src/api.co" {
    uses "Support"
    native "c" {
        include-dir "include"
        include-dir "../ThirdParty/musubi"
    }
}

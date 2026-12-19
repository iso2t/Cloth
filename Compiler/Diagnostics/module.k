module "Diagnostics" api="src/api.co" {
    native "c" {
        include-dir "include"
        include-dir "../ThirdParty/musubi"
    }
}

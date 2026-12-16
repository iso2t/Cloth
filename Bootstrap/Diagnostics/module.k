module "Diagnostics" api="src/api.co" {
    native "c" {
        include-dir "../../Diagnostics/include"
        include-dir "../../ThirdParty/musubi"
    }
}

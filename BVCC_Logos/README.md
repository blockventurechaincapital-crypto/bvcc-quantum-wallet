# BVCC Logos

Network and token logos (99) that the firmware draws beside review rows. `gen-logos.py` cuts each one to a circle, draws it on the review card's colour, scales it to 22 x 22 RGB565 and writes `../BVCC_Quantum_Signer/src/bvcc_logos.h` (about 9.7 KB).

```bash
python3 -P gen-logos.py   # needs Pillow; refuses to run if a source differs from png/SHA256SUMS
```

The order is `eth.js` `ICONS` and the firmware's `BVCC_ICON_*` values; the host tests check it. Which row gets which logo is decided in `eth.js` and `src/bvcc_eth.c` from the token table (chain and contract address), never from text in a request.

| File | Logo | Used for | Source |
|---|---|---|---|
| `eth.png` | Ethereum | ETH, WETH, the Ethereum network | dashboard `public/networks/ethereum.png` (equal to Trust Wallet's WETH logo) |
| `arbitrum.png` | Arbitrum | Arbitrum One and Arbitrum Sepolia | dashboard `public/networks/arbitrum.png` |
| `base.png` | Base | Base | dashboard `public/networks/base.png` |
| `bnb.png` | BNB | BNB Chain, WBNB | dashboard `public/networks/bsc.png` |
| `pol.png` | Polygon | Polygon, WPOL | dashboard `public/networks/polygon.png` |
| `usdc.png` | USDC | USDC | Trust Wallet assets, `blockchains/ethereum/assets/0xA0b86991c6218b36c1d19D4a2e9Eb0cE3606eB48/logo.png` |
| `usdt.png` | Tether | USDT, USDT0 | Trust Wallet assets, `blockchains/ethereum/assets/0xdAC17F958D2ee523a2206206994597C13D831ec7/logo.png` |
| `dai.png` | DAI | DAI | Trust Wallet assets, `blockchains/ethereum/assets/0x6B175474E89094C44Da98b954EedeAC495271d0F/logo.png` |
| `wbtc.png` | Wrapped BTC | WBTC | Trust Wallet assets, `blockchains/ethereum/assets/0x2260FAC5E5542a773Aa44fBCfeDf7C193bc2C599/logo.png` |
| `arb.png` | ARB | ARB | Trust Wallet assets, `blockchains/arbitrum/assets/0x912CE59144191C1204E64559FE8253a0e49E6548/logo.png` |
| `link.png` | Chainlink | LINK, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x514910771AF9Ca656af840dff83E8264EcF986CA/logo.png` |
| `uni.png` | Uniswap | UNI, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x1f9840a85d5aF5bf1D1762F925BDADdC4201F984/logo.png` |
| `aave.png` | Aave | AAVE, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x7Fc66500c84A76Ad7e9c93437bFc5Ac33E2DDaE9/logo.png` |
| `pepe.png` | Pepe | PEPE, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x6982508145454Ce325dDbE47a25d4ec3d2311933/logo.png` |
| `wsteth.png` | Lido wstETH | wstETH, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x7f39C581F595B53c5cb19bD0b3f8dA6c935E2Ca0/logo.png` |
| `weeth.png` | ether.fi weETH | weETH, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xCd5fE23C85820F7B72D0926FC9b05b43E359b7ee/logo.png` |
| `cbbtc.png` | Coinbase cbBTC | cbBTC, on every chain of the token list | CoinGecko `coinbase-wrapped-btc` image (Trust Wallet has none), converted to PNG |
| `usde.png` | Ethena USDe | USDe, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x4c9EDD5852cd905f086C759E8383e09bff1E68B3/logo.png` |
| `ena.png` | Ethena | ENA, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x57e114B691Db790C35207b2e685D4A43181e6061/logo.png` |
| `ldo.png` | Lido DAO | LDO, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x5A98FcBEA516Cf06857215779Fd812CA3beF1B32/logo.png` |
| `crv.png` | Curve | CRV, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xD533a949740bb3306d119CC777fa900bA034cd52/logo.png` |
| `gmx.png` | GMX | GMX, on every chain of the token list | Trust Wallet assets, `blockchains/arbitrum/assets/0xfc5A1A6EB076a2C7aD06eD22C90d7E710E35ad0a/logo.png` |
| `pendle.png` | Pendle | PENDLE, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x808507121B80c02388fAd14726482e061B8da827/logo.png` |
| `cake.png` | PancakeSwap | CAKE, on every chain of the token list | Trust Wallet assets, `blockchains/smartchain/assets/0x0E09FaBB73Bd3Ade0a17ECC321fD13a19e81cE82/logo.png` |
| `morpho.png` | Morpho | MORPHO, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x58D97B57BB95320F9a05dC918Aef65434969c2B2/logo.png` |
| `eurc.png` | EURC | EURC, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x1aBaEA1f7C830bD89Acc67eC4af516284b1bC33c/logo.png` |
| `btcb.png` | Binance Bitcoin | BTCB, on every chain of the token list | Trust Wallet assets, `blockchains/smartchain/assets/0x7130d2A12B9BCbFAe4f2634d864A1Ee1Ce3Ead9c/logo.png` |
| `cbeth.png` | Coinbase cbETH | cbETH, on every chain of the token list | Trust Wallet assets, `blockchains/base/assets/0x2Ae3F1Ec7F1F5012CFEab0185bfc7aa3cf0DEc22/logo.png` |
| `reth.png` | Rocket Pool rETH | rETH, on every chain of the token list | Trust Wallet assets, `blockchains/base/assets/0xB6fe221Fe9EeF5aBa221c348bA20A1Bf5e73624c/logo.png` |
| `tbtc.png` | tBTC | tBTC, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x18084fbA666a33d37592fA2633fD49a74DD93a88/logo.png` |
| `usds.png` | usds | USDS, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xdC035D45d973E3EC169d2276DDab16f1e407384F/logo.png` |
| `xaut.png` | tether-gold | XAUt, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x68749665FF8D2d112Fa859AA293F07A622782F38/logo.png` |
| `rlusd.png` | ripple-usd | RLUSD, on every chain of the token list | CoinGecko `ripple-usd` image (Trust Wallet has none), converted to PNG |
| `usdg.png` | global-dollar | USDG, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xe343167631d89B6Ffc58B88d6b7fB0228795491D/logo.png` |
| `pyusd.png` | paypal-usd | PYUSD, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x6c3ea9036406852006290770BEdFcAbA0e23A0e8/logo.png` |
| `ton.png` | the-open-network | TONCOIN, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x582d872A1B094FC48F5DE31D3B73F2D9bE47def1/logo.png` |
| `usd1.png` | usd1-wlfi | USD1, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x8d0D000Ee44948FC98c9B98A4FA4921476f08B0d/logo.png` |
| `shib.png` | shiba-inu | SHIB, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x95aD61b0a150d79219dCF64E1E6Cc01f0B64C4cE/logo.png` |
| `cro.png` | crypto-com-chain | CRO, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xA0b73E1Ff0B80914AB6fe0444E65848C4C34450b/logo.png` |
| `qnt.png` | quant-network | QNT, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x4a220E6096B25EADb88358cb44068A3248254675/logo.png` |
| `okb.png` | okb | OKB, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x75231F58b43240C9718Dd58B4967c5114342a86c/logo.png` |
| `leo.png` | leo-token | LEO, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x2AF5D2aD76741191D15Dfe7bF6aC92d4Bd912Ca3/logo.png` |
| `paxg.png` | pax-gold | PAXG, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x45804880De22913dAFE09f4980848ECE6EcbAf78/logo.png` |
| `usdd.png` | usdd | USDD, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x4f8e5DE400DE08B164E7421B3EE387f461beCD1A/logo.png` |
| `ondo.png` | ondo-finance | ONDO, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xfAbA6f8e4a5E8Ab82F62fe7C39859FA577269BE3/logo.png` |
| `sky.png` | sky | SKY, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x56072C95FAA701256059aa122697B133aDEd9279/logo.png` |
| `wld.png` | worldcoin-wld | WLD, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x163f8C2467924be0ae7B5347228CABF260318753/logo.png` |
| `mnt.png` | mantle | MNT, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x3c3a81e81dc49A522A592e7622A7E711c06bf354/logo.png` |
| `icp.png` | internet-computer | ICP, on every chain of the token list | CoinGecko `internet-computer` image (Trust Wallet has none), converted to PNG |
| `gho.png` | gho | GHO, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x40D16FC0246aD3160Ccc09B8D0D3A2cD28aE6C2f/logo.png` |
| `render.png` | render-token | RNDR, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x6De037ef9aD2725EB40118Bb1702EBb27e4Aeb24/logo.png` |
| `usd0.png` | usual-usd | USD0, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x73A15FeD60Bf67631dC6cd7Bc5B6e8da8190aCF5/logo.png` |
| `atom.png` | cosmos | ATOM, on every chain of the token list | Trust Wallet assets, `blockchains/smartchain/assets/0x0Eb3a705fc54725037CC9e008bDede697f62F335/logo.png` |
| `tusd.png` | true-usd | TUSD, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x0000000000085d4780B73119b644AE5ecd22b376/logo.png` |
| `nexo.png` | nexo | NEXO, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xB62132e35a6c13ee1EE0f84dC5d40bad8d815206/logo.png` |
| `inj.png` | injective-protocol | INJ, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xe28b3B32B6c345A34Ff64674606124Dd5Aceca30/logo.png` |
| `zro.png` | layerzero | ZRO, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x6985884C4392D348587B19cb9eAAf157F13271cd/logo.png` |
| `ethfi.png` | ether-fi | ETHFI, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xFe0c30065B384F05761f15d0CC899D4F9F9Cc0eB/logo.png` |
| `strk.png` | starknet | STRK, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xCa14007Eff0dB1f8135f4C25B34De49AB0d42766/logo.png` |
| `fdusd.png` | first-digital-usd | FDUSD, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xc5f0f7b66764F6ec8C8Dff7BA683102295E16409/logo.png` |
| `aero.png` | aero | AERO(3f5b), on every chain of the token list | CoinGecko `aero` image (Trust Wallet has none), converted to PNG |
| `aerodrome.png` | aerodrome-finance | AERO(9401), on every chain of the token list | Trust Wallet assets, `blockchains/base/assets/0x940181a94A35A4569E4529A3CDfB74e38FD98631/logo.png` |
| `ohm.png` | olympus | OHM, on every chain of the token list | CoinGecko `olympus` image (Trust Wallet has none), converted to PNG |
| `spx.png` | spx6900 | SPX, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xE0f63A424a4439cBE457D80E4f4b51aD25b2c56C/logo.png` |
| `fet.png` | fetch-ai | FET, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xaea46A60368A7bD060eec7DF8CBa43b7EF41Ad85/logo.png` |
| `pengu.png` | pudgy-penguins | PENGU, on every chain of the token list | CoinGecko `pudgy-penguins` image (Trust Wallet has none), converted to PNG |
| `gno.png` | gnosis | GNO, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x6810e776880C02933D47DB1b9fc05908e5386b96/logo.png` |
| `wlfi.png` | world-liberty-financial | WLFI, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xdA5e1988097297dCdc1f90D4dFE7909e847CBeF6/logo.png` |
| `virtual.png` | virtual-protocol | VIRTUAL, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x44ff8620b8cA30902395A7bD3F2407e1A091BF73/logo.png` |
| `bonk.png` | bonk | Bonk, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x1151CB3d861920e07a38e03eEAd12C32178567F6/logo.png` |
| `grt.png` | the-graph | GRT, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xc944E90C64B2c07662A292be6244BDf05Cda44a7/logo.png` |
| `floki.png` | floki | FLOKI, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xcf0C122c6b73ff809C693DB761e7BaeBe62b6a2E/logo.png` |
| `crvusd.png` | crvusd | crvUSD, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xf939E0A03FB07F59A73314E73794Be0E57ac1b4E/logo.png` |
| `jasmy.png` | jasmycoin | JASMY, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x7420B4b9a0110cdC71fB720908340C03F9Bc03EC/logo.png` |
| `ens.png` | ethereum-name-service | ENS, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xC18360217D8F7Ab5e7c516566761Ea12Ce7F9D72/logo.png` |
| `comp.png` | compound-governance-token | COMP, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xc00e94Cb662C3520282E6f5717214004A7f26888/logo.png` |
| `twt.png` | trust-wallet-token | TWT, on every chain of the token list | Trust Wallet assets, `blockchains/smartchain/assets/0x4B0F1812e5Df2A09796481Ff14017e6005508003/logo.png` |
| `mana.png` | decentraland | MANA, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x0F5D2fB29fb7d3CFeE444a200298f468908cC942/logo.png` |
| `axs.png` | axie-infinity | AXS, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xBB0E17EF65F82Ab018d8EDd776e8DD940327B28b/logo.png` |
| `frxusd.png` | frax-usd | frxUSD, on every chain of the token list | CoinGecko `frax-usd` image (Trust Wallet has none), converted to PNG |
| `bat.png` | basic-attention-token | BAT, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x0D8775F648430679A709E98d2b0Cb6250d2887EF/logo.png` |
| `sand.png` | the-sandbox | SAND, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x3845badAde8e6dFF049820680d1F14bD3903a5d0/logo.png` |
| `cvx.png` | convex-finance | CVX, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x4e3FBD56CD56c3e72c1403e103b45Db9da5B9D2B/logo.png` |
| `fluid.png` | instadapp | FLUID, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x6f40d4A6237C257fff2dB00FA0510DeEECd303eb/logo.png` |
| `syrup.png` | syrup | SYRUP, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x643C4E15d7d62Ad0aBeC4a9BD4b001aA3Ef52d66/logo.png` |
| `glm.png` | golem | GLM, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x7DD9c5Cba05E151C895FDe1CF355C9A1D5DA6429/logo.png` |
| `chz.png` | chiliz | CHZ, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x3506424F91fD33084466F402d5D97f05F8e3b4AF/logo.png` |
| `eigen.png` | eigenlayer | EIGEN, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xec53bF9167f50cDEB3Ae105f56099aaaB9061F83/logo.png` |
| `1inch.png` | 1inch | 1INCH, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x111111111117dC0aa78b770fA6A738034120C302/logo.png` |
| `zk.png` | zksync | ZK, on every chain of the token list | CoinGecko `zksync` image (Trust Wallet has none), converted to PNG |
| `snx.png` | havven | SNX, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xC011a73ee8576Fb46F5E1c5751cA3B9Fe0af2a6F/logo.png` |
| `imx.png` | immutable-x | IMX, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xF57e7e7C23978C3cAEC3C3548E3D615c346e79fF/logo.png` |
| `rsr.png` | reserve-rights-token | RSR, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x320623b8E4fF03373931769A31Fc52A4E78B5d70/logo.png` |
| `dola.png` | dola-usd | DOLA, on every chain of the token list | CoinGecko `dola-usd` image (Trust Wallet has none), converted to PNG |
| `zrx.png` | 0x | ZRX, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xE41d2489571d322189246DaFA5ebDe1F4699F498/logo.png` |
| `ath.png` | aethir | ATH, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xbe0Ed4138121EcFC5c0E56B40517da27E6c5226B/logo.png` |
| `gala.png` | gala | GALA, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0xd1d2Eb1B1e90B638588728b4130137D262C87cae/logo.png` |
| `ausd.png` | agora-dollar | AUSD, on every chain of the token list | Trust Wallet assets, `blockchains/ethereum/assets/0x00000000eFE302BEAA2b3e6e1b18d08D69a9012a/logo.png` |
| `ufi.png` | purefi | UFI (PureFi), on Ethereum, BNB Chain and Polygon; added at BVCC's request | CoinGecko `purefi` image (Trust Wallet has none) |

Trust Wallet assets: https://github.com/trustwallet/assets (master, fetched 2026-12-08; the token-list logos from commit ee69aaea4341940431862540dfb43768fca75e3d, 2026-12-15). The token-list logos are given to a token's contracts by its CoinGecko id (`../BVCC_Quantum_Wallet_Account/tools/gen-token-list.mjs`). The logos are trademarks of their owners and are shown only to identify each network and token.
